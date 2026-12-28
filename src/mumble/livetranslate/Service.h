// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_

#include "AudioTap.h"
#include "Lane.h"
#include "Prompt.h"
#include "SpeechStream.h"
#include "WebServer.h"

#include <QtCore/QDir>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <atomic>
#include <functional>
#include <memory>
#include <unordered_map>

class ClientUser;

namespace LiveTranslate {

/// Translates what other users say and presents it on a web page, which is served to browsers on this computer.
class Service : public QObject {
	Q_OBJECT
public:
	/// What the service has to know about the rest of the client
	struct Environment {
		std::function< QString(quint32 session) > speakerName;
		std::function< bool() > isConnected;
		std::function< bool() > isDeafened;
		/// Time after which the translation stops if no page is open. Closing the page looks like stopping, but the
		/// service would continue to cost money. Reloading the page must not have an effect, though.
		int unattendedMs = 60 * 1000;
	};

	/// @param directory The directory in which the configuration is stored
	Service(const QDir &directory, Environment environment, QObject *parent = nullptr);
	~Service() override;

	/// Starts the web server if necessary
	///
	/// @returns The address of the page or an empty URL if the server couldn't be started
	QUrl open();
	bool startsWithClient() const;

	bool isRunning() const { return m_running; }

	/// Called on the audio thread
	void addAudio(quint32 session, unsigned int sampleRate, const float *pcm, unsigned int frames,
				  unsigned int channels);

private:
	enum class State { Idle, Connecting, Running, Error };

	struct Utterance {
		quint32 session = 0;
		QString speaker;
		qint64 start = 0;
		/// Audio that hasn't been passed to a lane yet
		QByteArray pcm;
		bool ended = false;
		Lane *lane = nullptr;
	};
	struct Speaker {
		std::unique_ptr< SpeechStream > stream;
		std::shared_ptr< Utterance > utterance;
	};

	void loadConfig();
	void saveConfig() const;
	/// Applies the settings that the web page sent
	void updateConfig(const QJsonObject &changes);
	QString providerSetting(const char *key) const;
	QString model() const;
	int maxLanes() const;
	SessionConfig sessionConfig() const;
	PromptOptions promptOptions() const;

	WebServer::Response handleRequest(const QByteArray &method, const QByteArray &path, const QJsonObject &body);
	QJsonObject state() const;
	QJsonObject status() const;
	QJsonObject statistics() const;

	void start();
	void stop();
	void setState(State state, const QString &message = {});
	/// Shows a problem for a while that doesn't affect the state
	void showWarning(const QString &message);
	void updateState(qint64 now);
	void broadcastState();
	Lane *createLane();
	void removeLanes();
	void handleFailure(Lane *lane, const QString &reason, bool rejected);
	void handleCaption(const Caption &caption);

	void tick();
	void process(quint32 session, const SpeechStream::Result &result, qint64 now);
	void assignLanes(qint64 now);
	void connectLanes(qint64 now);
	void dropWaiting(qint64 now);
	void broadcastStatus(qint64 now);

	const QDir m_directory;
	const Environment m_environment;
	QJsonObject m_config;
	std::unique_ptr< WebServer > m_server;

	AudioTap m_tap;
	std::atomic< bool > m_running{ false };
	QTimer m_timer;

	State m_state = State::Idle;
	QString m_message;
	/// Time at which m_message disappears or 0
	qint64 m_messageUntil = 0;
	/// Whether the service accepted at least one session of the current run
	bool m_wasAccepted    = false;
	qint64 m_lastAttended = 0;
	/// Parameters of the current run
	unsigned int m_inputRate = 0;
	int m_maxUtteranceMs     = 0;

	QList< Lane * > m_lanes;
	std::unordered_map< quint32, Speaker > m_speakers;
	/// Utterances that no lane is available for yet
	QList< std::shared_ptr< Utterance > > m_waiting;
	QList< Caption > m_captions;

	qint64 m_sentBytes     = 0;
	qint64 m_receivedBytes = 0;
	int m_skipped          = 0;
	qint64 m_lastBroadcast = 0;
	QJsonObject m_lastStatus;
	QJsonObject m_lastStatistics;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_
