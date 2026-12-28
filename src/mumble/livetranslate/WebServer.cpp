// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "WebServer.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

namespace LiveTranslate {

namespace {
	constexpr qsizetype MAX_HEADER_SIZE  = 16 * 1024;
	constexpr qsizetype MAX_BODY_SIZE    = 256 * 1024;
	constexpr qint64 MAX_LISTENER_BUFFER = 4 * 1024 * 1024;
	constexpr int REQUEST_TIMEOUT_MS     = 10 * 1000;
	constexpr int PORT_ATTEMPTS          = 20;

	struct StaticFile {
		const char *path;
		const char *resource;
		const char *type;
	};
	constexpr StaticFile STATIC_FILES[] = {
		{ "/", ":/livetranslate/index.html", "text/html; charset=utf-8" },
		{ "/app.js", ":/livetranslate/app.js", "text/javascript; charset=utf-8" },
		{ "/style.css", ":/livetranslate/style.css", "text/css; charset=utf-8" },
		{ "/eve-terms.json", ":/livetranslate/eve-terms.json", "application/json" },
		{ "/eve-sde.json", ":/livetranslate/eve-sde.json", "application/json" },
	};

	/// Compares without revealing the position of the first difference through the elapsed time
	bool isSameToken(const QByteArray &a, const QByteArray &b) {
		if (a.size() != b.size()) {
			return false;
		}
		int difference = 0;
		for (qsizetype i = 0; i < a.size(); ++i) {
			difference |= a[i] ^ b[i];
		}
		return difference == 0;
	}
} // namespace

WebServer::WebServer(const QByteArray &token, Handler handler, QObject *parent)
	: QObject(parent), m_token(token), m_handler(std::move(handler)) {
	// The global proxy must not apply to the server
	m_server.setProxy(QNetworkProxy::NoProxy);
	connect(&m_server, &QTcpServer::newConnection, this, [this]() {
		while (QTcpSocket *socket = m_server.nextPendingConnection()) {
			handleConnection(socket);
		}
	});
}

WebServer::~WebServer() {
	// Deleting the server closes the connections, which must not reach the members that are already gone by then
	for (QTcpSocket *socket : m_server.findChildren< QTcpSocket * >()) {
		socket->disconnect(this);
	}
}

bool WebServer::listen(quint16 port) {
	for (int i = 0; i < PORT_ATTEMPTS; ++i) {
		if (m_server.listen(QHostAddress::LocalHost, static_cast< quint16 >(port + i))) {
			return true;
		}
	}
	return false;
}

QUrl WebServer::url() const {
	QUrl url;
	url.setScheme(QStringLiteral("http"));
	url.setHost(QStringLiteral("127.0.0.1"));
	url.setPort(port());
	url.setPath(QStringLiteral("/"));
	// Browsers don't send the fragment, so that the token doesn't end up in any log
	url.setFragment(QString::fromLatin1(m_token));
	return url;
}

void WebServer::broadcast(const QJsonObject &event) {
	if (m_listeners.isEmpty()) {
		return;
	}
	const QByteArray data                = "data: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n";
	const QSet< QTcpSocket * > listeners = m_listeners;
	for (QTcpSocket *socket : listeners) {
		if (socket->bytesToWrite() > MAX_LISTENER_BUFFER) {
			// The page doesn't keep up, for example because the browser suspended it. It reconnects on its own.
			socket->abort();
		} else {
			socket->write(data);
		}
	}
}

void WebServer::handleConnection(QTcpSocket *socket) {
	m_requests.insert(socket, {});
	connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { handleData(socket); });
	connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
		m_requests.remove(socket);
		m_listeners.remove(socket);
		socket->deleteLater();
	});
	QTimer::singleShot(REQUEST_TIMEOUT_MS, socket, [this, socket]() {
		if (!m_listeners.contains(socket)) {
			socket->abort();
		}
	});
}

void WebServer::handleData(QTcpSocket *socket) {
	const QByteArray data = socket->readAll();
	auto request          = m_requests.find(socket);
	if (request == m_requests.end()) {
		// The request has already been handled
		return;
	}
	*request += data;

	const qsizetype headerEnd = request->indexOf("\r\n\r\n");
	if (headerEnd < 0) {
		if (request->size() > MAX_HEADER_SIZE) {
			socket->abort();
		}
		return;
	}

	const QList< QByteArray > lines       = request->left(headerEnd).split('\n');
	const QList< QByteArray > requestLine = lines.first().trimmed().split(' ');
	QHash< QByteArray, QByteArray > headers;
	for (const QByteArray &line : lines.mid(1)) {
		const qsizetype colon = line.indexOf(':');
		headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
	}

	const qsizetype bodySize = headers.value("content-length").toInt();
	if (requestLine.size() != 3 || bodySize < 0 || bodySize > MAX_BODY_SIZE) {
		m_requests.erase(request);
		respondJson(socket, 400, {});
		return;
	}
	if (request->size() - headerEnd - 4 < bodySize) {
		return;
	}

	const QByteArray body = request->mid(headerEnd + 4, bodySize);
	m_requests.erase(request);
	handleRequest(socket, requestLine[0], requestLine[1].split('?').first(), headers, body);
}

void WebServer::handleRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &path,
							  const QHash< QByteArray, QByteArray > &headers, const QByteArray &body) {
	// Checking the host prevents that a web site gains access by letting its own domain point to this computer
	const QByteArray portSuffix = ':' + QByteArray::number(port());
	const QByteArray host       = headers.value("host");
	const QByteArray origin     = headers.value("origin");
	if ((host != "127.0.0.1" + portSuffix && host != "localhost" + portSuffix)
		|| (!origin.isEmpty() && origin != "http://" + host)) {
		respondJson(socket, 403, {});
		return;
	}

	if (method == "GET") {
		for (const StaticFile &file : STATIC_FILES) {
			if (path == file.path) {
				QFile resource(QString::fromLatin1(file.resource));
				if (resource.open(QIODevice::ReadOnly)) {
					respond(socket, 200, file.type, resource.readAll());
					return;
				}
			}
		}
	}

	if (!path.startsWith("/api/")) {
		respondJson(socket, 404, {});
		return;
	}
	if (!isSameToken(headers.value("x-mumble-token"), m_token)) {
		respondJson(socket, 401, {});
		return;
	}

	if (method == "GET" && path == "/api/events") {
		m_listeners.insert(socket);
		socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
					  "Connection: close\r\n\r\n");
		socket->write("data: " + QJsonDocument(m_handler("GET", "/api/state", {}).body).toJson(QJsonDocument::Compact)
					  + "\n\n");
		return;
	}

	const Response response = m_handler(method, path, QJsonDocument::fromJson(body).object());
	respondJson(socket, response.status, response.body);
}

void WebServer::respondJson(QTcpSocket *socket, int status, const QJsonObject &body) {
	respond(socket, status, "application/json", QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void WebServer::respond(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body) {
	socket->write("HTTP/1.1 " + QByteArray::number(status) + " \r\nContent-Type: " + type
				  + "\r\nContent-Length: " + QByteArray::number(body.size())
				  + "\r\nCache-Control: no-store\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\n"
					"Referrer-Policy: no-referrer\r\nCross-Origin-Resource-Policy: same-origin\r\n"
					"Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; "
					"connect-src 'self'; img-src 'self' data:; base-uri 'none'; form-action 'none'; "
					"frame-ancestors 'none'\r\n\r\n"
				  + body);
	socket->disconnectFromHost();
}

} // namespace LiveTranslate
