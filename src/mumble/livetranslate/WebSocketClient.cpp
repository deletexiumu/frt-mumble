// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "WebSocketClient.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRandomGenerator>
#include <QtCore/QtEndian>
#include <QtNetwork/QNetworkProxyFactory>

namespace LiveTranslate {

namespace {
	constexpr int HANDSHAKE_TIMEOUT_MS     = 15000;
	constexpr qsizetype MAX_HANDSHAKE_SIZE = 64 * 1024;
	constexpr quint64 MAX_MESSAGE_SIZE     = 16 * 1024 * 1024;

	constexpr quint8 OP_CONTINUATION = 0x0;
	constexpr quint8 OP_TEXT         = 0x1;
	constexpr quint8 OP_BINARY       = 0x2;
	constexpr quint8 OP_CLOSE        = 0x8;
	constexpr quint8 OP_PING         = 0x9;
	constexpr quint8 OP_PONG         = 0xA;

	QByteArray headerValue(const QList< QByteArray > &lines, const QByteArray &name) {
		for (const QByteArray &line : lines) {
			const qsizetype colon = line.indexOf(':');
			if (colon > 0 && line.left(colon).trimmed().compare(name, Qt::CaseInsensitive) == 0) {
				return line.mid(colon + 1).trimmed();
			}
		}
		return {};
	}

	/// Extracts the message from a response that declines the connection. Most services send JSON.
	QString errorMessage(const QByteArray &body) {
		// The body might be chunked, in which case the length of the chunk precedes the actual content
		const qsizetype begin    = body.indexOf('{');
		const qsizetype end      = body.lastIndexOf('}');
		const QJsonObject object = QJsonDocument::fromJson(body.mid(begin, end - begin + 1)).object();
		const QJsonValue error   = object["error"];
		for (const QJsonValue &message :
			 std::initializer_list< QJsonValue >{ error.toObject()["message"], error, object["message"] }) {
			if (!message.toString().isEmpty()) {
				return message.toString();
			}
		}
		return QString::fromUtf8(body).trimmed();
	}
} // namespace

QNetworkProxy WebSocketClient::findProxy(const QUrl &url) {
	// The proxy that is configured in Mumble takes precedence over the one of the system
	if (QNetworkProxy::applicationProxy().type() != QNetworkProxy::NoProxy) {
		return QNetworkProxy::DefaultProxy;
	}

	QUrl queryUrl = url;
	if (url.scheme().startsWith(QLatin1String("ws"))) {
		queryUrl.setScheme(url.scheme() == QLatin1String("wss") ? QStringLiteral("https") : QStringLiteral("http"));
	}
	for (const QNetworkProxy &proxy : QNetworkProxyFactory::systemProxyForQuery(QNetworkProxyQuery(queryUrl))) {
		if (proxy.type() == QNetworkProxy::NoProxy || proxy.capabilities() & QNetworkProxy::TunnelingCapability) {
			return proxy;
		}
	}
	return QNetworkProxy::NoProxy;
}

WebSocketClient::WebSocketClient(QObject *parent) : QObject(parent) {
	m_timeout.setSingleShot(true);

	connect(&m_timeout, &QTimer::timeout, this, [this]() { fail(ABNORMAL_CLOSURE, tr("Connection timed out")); });
	connect(&m_socket, &QSslSocket::connected, this, [this]() {
		if (m_socket.mode() == QSslSocket::UnencryptedMode) {
			sendHandshake();
		}
	});
	connect(&m_socket, &QSslSocket::encrypted, this, &WebSocketClient::sendHandshake);
	connect(&m_socket, &QSslSocket::readyRead, this, [this]() {
		m_buffer += m_socket.readAll();
		if (m_state == State::Handshake) {
			readHandshake();
		}
		if (m_state == State::Open) {
			readFrames();
		}
	});
	connect(&m_socket, &QSslSocket::errorOccurred, this, [this]() { fail(ABNORMAL_CLOSURE, m_socket.errorString()); });
}

WebSocketClient::~WebSocketClient() {
	m_state = State::Closed;
	m_socket.disconnect(this);
}

void WebSocketClient::open(const QUrl &url, const Headers &headers) {
	m_url     = url;
	m_headers = headers;
	m_state   = State::Connecting;
	m_timeout.start(HANDSHAKE_TIMEOUT_MS);

	const bool secure  = url.scheme() == QLatin1String("wss") || url.scheme() == QLatin1String("https");
	const quint16 port = static_cast< quint16 >(url.port(secure ? 443 : 80));

	m_socket.setProxy(findProxy(url));

	if (secure) {
		m_socket.connectToHostEncrypted(url.host(), port);
	} else {
		m_socket.connectToHost(url.host(), port);
	}
}

void WebSocketClient::sendText(const QByteArray &message) {
	if (m_state == State::Open) {
		sendFrame(OP_TEXT, message);
	}
}

void WebSocketClient::close() {
	if (m_state == State::Open) {
		sendFrame(OP_CLOSE, QByteArray::fromHex("03e8"));
	}
	m_state = State::Closed;
	m_timeout.stop();
	m_socket.disconnectFromHost();
}

void WebSocketClient::sendHandshake() {
	m_state = State::Handshake;

	QByteArray nonce(16, Qt::Uninitialized);
	QRandomGenerator::system()->fillRange(reinterpret_cast< quint32 * >(nonce.data()), 4);
	m_key = nonce.toBase64();

	QByteArray target = m_url.path(QUrl::FullyEncoded).toLatin1();
	if (target.isEmpty()) {
		target = "/";
	}
	if (m_url.hasQuery()) {
		target += '?' + m_url.query(QUrl::FullyEncoded).toLatin1();
	}
	QByteArray host = m_url.host(QUrl::FullyEncoded).toLatin1();
	if (m_url.port() != -1) {
		host += ':' + QByteArray::number(m_url.port());
	}

	QByteArray request = "GET " + target + " HTTP/1.1\r\nHost: " + host
						 + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13"
						   "\r\nSec-WebSocket-Key: "
						 + m_key + "\r\nUser-Agent: Mumble\r\n";
	for (const auto &header : m_headers) {
		request += header.first + ": " + header.second + "\r\n";
	}
	m_socket.write(request + "\r\n");
}

void WebSocketClient::readHandshake() {
	const qsizetype end = m_buffer.indexOf("\r\n\r\n");
	if (end < 0) {
		if (m_buffer.size() > MAX_HANDSHAKE_SIZE) {
			fail(ABNORMAL_CLOSURE, tr("Invalid response from the server"));
		}
		return;
	}

	const QList< QByteArray > lines      = m_buffer.left(end).split('\n');
	const QList< QByteArray > statusLine = lines.first().trimmed().split(' ');
	const int status                     = statusLine.size() > 1 ? statusLine[1].toInt() : 0;

	if (status != 101) {
		// Wait for the body, as it contains the reason
		const QByteArray body      = m_buffer.mid(end + 4);
		const qsizetype bodyLength = qMin< qsizetype >(headerValue(lines, "Content-Length").toInt(), 4096);
		if (body.size() < bodyLength) {
			return;
		}
		fail(status ? status : ABNORMAL_CLOSURE,
			 body.isEmpty() ? QString::fromLatin1(lines.first().trimmed()) : errorMessage(body));
		return;
	}

	const QByteArray challenge = m_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
	const QByteArray accept    = QCryptographicHash::hash(challenge, QCryptographicHash::Sha1).toBase64();
	if (headerValue(lines, "Sec-WebSocket-Accept") != accept) {
		fail(ABNORMAL_CLOSURE, tr("Invalid response from the server"));
		return;
	}

	m_buffer.remove(0, end + 4);
	m_timeout.stop();
	m_state = State::Open;
	emit opened();
}

void WebSocketClient::readFrames() {
	while (m_state == State::Open && m_buffer.size() >= 2) {
		const quint8 first  = static_cast< quint8 >(m_buffer[0]);
		const quint8 second = static_cast< quint8 >(m_buffer[1]);
		const bool final    = first & 0x80;
		const quint8 opcode = first & 0x0F;

		qsizetype headerSize = 2;
		quint64 length       = second & 0x7F;
		if (length >= 126) {
			headerSize += length == 126 ? 2 : 8;
			if (m_buffer.size() < headerSize) {
				return;
			}
			length = length == 126 ? qFromBigEndian< quint16 >(m_buffer.constData() + 2)
								   : qFromBigEndian< quint64 >(m_buffer.constData() + 2);
		}

		// Extensions are never negotiated and servers must not mask their frames
		if ((first & 0x70) || (second & 0x80) || length > MAX_MESSAGE_SIZE - static_cast< quint64 >(m_message.size())) {
			fail(ABNORMAL_CLOSURE, tr("Invalid response from the server"));
			return;
		}
		if (static_cast< quint64 >(m_buffer.size() - headerSize) < length) {
			return;
		}

		const QByteArray payload = m_buffer.mid(headerSize, static_cast< qsizetype >(length));
		m_buffer.remove(0, headerSize + static_cast< qsizetype >(length));

		switch (opcode) {
			case OP_TEXT:
			case OP_BINARY:
				m_message.clear();
				[[fallthrough]];
			case OP_CONTINUATION:
				m_message += payload;
				if (final) {
					const QByteArray message = m_message;
					m_message.clear();
					emit messageReceived(message);
				}
				break;
			case OP_PING:
				sendFrame(OP_PONG, payload);
				break;
			case OP_CLOSE: {
				const int code = payload.size() >= 2 ? qFromBigEndian< quint16 >(payload.constData()) : 1005;
				sendFrame(OP_CLOSE, payload.left(2));
				fail(code, QString::fromUtf8(payload.mid(2)));
				return;
			}
			default:
				break;
		}
	}
}

void WebSocketClient::sendFrame(quint8 opcode, const QByteArray &payload) {
	QByteArray frame;
	frame.reserve(payload.size() + 14);
	frame += static_cast< char >(0x80 | opcode);

	const qsizetype length = payload.size();
	if (length < 126) {
		frame += static_cast< char >(0x80 | length);
	} else if (length <= 0xFFFF) {
		frame += static_cast< char >(0x80 | 126);
		frame.resize(4);
		qToBigEndian(static_cast< quint16 >(length), frame.data() + 2);
	} else {
		frame += static_cast< char >(0x80 | 127);
		frame.resize(10);
		qToBigEndian(static_cast< quint64 >(length), frame.data() + 2);
	}

	char mask[4];
	qToBigEndian(QRandomGenerator::system()->generate(), mask);
	frame.append(mask, 4);

	const qsizetype offset = frame.size();
	frame += payload;
	char *data = frame.data() + offset;
	for (qsizetype i = 0; i < length; ++i) {
		data[i] = static_cast< char >(data[i] ^ mask[i % 4]);
	}
	m_socket.write(frame);
}

void WebSocketClient::fail(int code, const QString &reason) {
	if (m_state == State::Closed) {
		return;
	}
	m_state = State::Closed;
	m_timeout.stop();
	m_socket.disconnectFromHost();
	emit closed(code, reason);
}

} // namespace LiveTranslate
