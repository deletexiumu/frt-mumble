// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_WEBSOCKETCLIENT_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_WEBSOCKETCLIENT_H_

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPair>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QSslSocket>

namespace LiveTranslate {

using Headers = QList< QPair< QByteArray, QByteArray > >;

/// Minimal WebSocket client (RFC 6455). The Qt WebSockets module is not part of the build environment that is used for
/// the releases.
class WebSocketClient : public QObject {
	Q_OBJECT
public:
	/// Code passed to closed() if the connection failed without the server stating a reason
	static constexpr int ABNORMAL_CLOSURE = 1006;

	/// @returns The proxy that has to be used for connections to the given address
	static QNetworkProxy findProxy(const QUrl &url);

	explicit WebSocketClient(QObject *parent = nullptr);
	~WebSocketClient() override;

	/// Must only be called once per object
	void open(const QUrl &url, const Headers &headers);
	void sendText(const QByteArray &message);
	void close();

signals:
	void opened();
	void messageReceived(const QByteArray &message);
	/// Emitted once, if the connection could not be established or has ended without close() having been called.
	///
	/// @param code The close code, or the HTTP status if the server declined the connection
	void closed(int code, const QString &reason);

private:
	enum class State { Connecting, Handshake, Open, Closed };

	void sendHandshake();
	void readHandshake();
	void readFrames();
	void sendFrame(quint8 opcode, const QByteArray &payload);
	void fail(int code, const QString &reason);

	QSslSocket m_socket;
	QTimer m_timeout;
	QUrl m_url;
	Headers m_headers;
	QByteArray m_key;
	QByteArray m_buffer;
	QByteArray m_message;
	State m_state = State::Closed;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_WEBSOCKETCLIENT_H_
