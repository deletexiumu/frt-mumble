// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_WEBSERVER_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_WEBSERVER_H_

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QUrl>
#include <QtNetwork/QTcpServer>

#include <functional>

class QTcpSocket;

namespace LiveTranslate {

/// Serves the web page to browsers on this computer. Everything except for the static files requires the token, as
/// other users, programs and web sites are able to connect as well.
class WebServer : public QObject {
	Q_OBJECT
public:
	struct Response {
		int status = 200;
		QJsonObject body;
	};
	using Handler =
		std::function< Response(const QByteArray &method, const QByteArray &path, const QJsonObject &body) >;

	/// @param handler Handles the requests below /api/
	WebServer(const QByteArray &token, Handler handler, QObject *parent = nullptr);

	~WebServer() override;

	/// Listens on the first available port, beginning with the given one
	bool listen(quint16 port);
	bool isListening() const { return m_server.isListening(); }
	quint16 port() const { return m_server.serverPort(); }
	/// The address of the page including the token
	QUrl url() const;

	/// Sends an event to all pages
	void broadcast(const QJsonObject &event);
	bool hasListeners() const { return !m_listeners.isEmpty(); }

private:
	void handleConnection(QTcpSocket *socket);
	void handleData(QTcpSocket *socket);
	void handleRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &path,
					   const QHash< QByteArray, QByteArray > &headers, const QByteArray &body);
	void respond(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body);
	void respondJson(QTcpSocket *socket, int status, const QJsonObject &body);

	const QByteArray m_token;
	const Handler m_handler;
	QTcpServer m_server;
	QHash< QTcpSocket *, QByteArray > m_requests;
	QSet< QTcpSocket * > m_listeners;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_WEBSERVER_H_
