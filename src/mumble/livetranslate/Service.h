// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_

#include "AudioTap.h"
#include "Interpreter.h"
#include "Prompt.h"
#include "WebServer.h"

#include <QtCore/QDir>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <atomic>
#include <functional>
#include <memory>

class QNetworkAccessManager;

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
		/// Lets addMicrophone() receive audio
		std::function< void(bool enable) > captureMicrophone;
		/// Keeps the audio of the microphone from being transmitted to the server
		std::function< void(bool enable) > suppressTransmission;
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
	/// Called on the audio thread
	void addMicrophone(unsigned int sampleRate, const short *pcm, unsigned int frames);

private:
	enum class State { Idle, Connecting, Running, Error };

	void loadConfig();
	void saveConfig() const;
	/// Applies the settings that the web page sent
	void updateConfig(const QJsonObject &changes);
	QString providerSetting(const char *key) const;
	QString model() const;
	SessionConfig sessionConfig() const;
	PromptOptions promptOptions() const;
	/// The configuration for translating what the user of this client says
	SessionConfig ownSessionConfig(const QString &language) const;
	/// Fills in everything that doesn't depend on the languages
	SessionConfig sessionConfig(const PromptOptions &options) const;
	/// @returns Why the configuration can't be used or an empty string
	QString findProblem(const SessionConfig &config) const;

	WebServer::Response handleRequest(const QByteArray &method, const QByteArray &path, const QJsonObject &body);
	QJsonObject state() const;
	QJsonObject status() const;
	QJsonObject statistics() const;

	/// Asks the service for the models that it offers
	void fetchModels();

	void start();
	void stop();
	void setState(State state, const QString &message = {});
	/// Shows a problem for a while that doesn't affect the state
	void showWarning(const QString &message);
	void updateState(qint64 now);
	void broadcastState();
	Interpreter *createInterpreter(const SessionConfig &config, const Interpreter::Options &options);
	/// Sets the pointer to nullptr
	void removeInterpreter(Interpreter *&interpreter);
	void handleCaption(const Caption &caption);

	/// The page calls this repeatedly while the button is being held
	void hold();
	void release();
	void startCapture();
	Interpreter *createOwnInterpreter(const SessionConfig &config);
	void retranslate(quint64 captionID, const QString &source);
	void editTranslation(quint64 captionID, const QString &target);
	void endCapture(qint64 now);
	void tickCapture(qint64 now);

	void tick();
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
	qint64 m_lastAttended = 0;

	/// Only exists while the translation is running
	Interpreter *m_interpreter = nullptr;

	/// Translates what the user of this client says. Created on demand.
	Interpreter *m_ownInterpreter = nullptr;
	/// Interpreters for own speech in other languages. They are removed as soon as they are done.
	QList< Interpreter * > m_finishing;
	AudioTap m_microphone;
	std::atomic< bool > m_isCapturing{ false };
	bool m_gotMicrophone  = false;
	qint64 m_captureUntil = 0;
	/// Number of ticks after which the button counts as released, unless the page reports it again. 0 if it is not
	/// being held. Counting instead of measuring the time makes sure that a blocked event loop doesn't have an effect.
	int m_holdTicks        = 0;
	bool m_isSuppressed    = false;
	qint64 m_suppressUntil = 0;

	QList< Caption > m_captions;

	QNetworkAccessManager *m_network;
	/// The models that the selected provider offers. Empty if they are unknown.
	QStringList m_models;

	double m_sentSeconds   = 0;
	double m_cost          = 0;
	int m_skipped          = 0;
	qint64 m_lastBroadcast = 0;
	QJsonObject m_lastStatus;
	QJsonObject m_lastStatistics;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_SERVICE_H_
