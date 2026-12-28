// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_INTERPRETER_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_INTERPRETER_H_

#include "AudioTap.h"
#include "Lane.h"
#include "Protocol.h"
#include "SpeechStream.h"

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

namespace LiveTranslate {

/// Translates what several speakers say with the help of one or more connections to a service
class Interpreter : public QObject {
	Q_OBJECT
public:
	struct Options {
		/// How many utterances are translated at the same time. Others have to wait.
		int maxLanes = 1;
		/// The RMS above which audio is regarded as speech. If it is 0, everything belongs to the utterance until
		/// endSpeech() is called.
		float threshold = 0;
		/// Whether to look for the service again after it became unavailable, even though nobody is speaking
		bool keepAvailable = false;
	};
	using SpeakerName = std::function< QString(quint32 session) >;

	Interpreter(const SessionConfig &config, const Options &options, SpeakerName speakerName,
				QObject *parent = nullptr);

	const SessionConfig &config() const { return m_config; }

	/// Establishes a connection ahead of the first utterance
	void connectToService();

	void addAudio(const AudioTap::Block &block, qint64 now);
	/// Ends the current utterance of the speaker. Otherwise, it ends after a pause.
	void endSpeech(quint32 session, qint64 now);
	/// Translates the corrected source of a caption
	void translateText(const Caption &caption, const QString &source, qint64 now);
	/// Has to be called regularly
	void tick(qint64 now);

	/// Whether anything is still being translated or waiting for it
	bool isBusy(qint64 now) const;
	/// Whether the service is available
	bool isWorking() const;
	/// The names of those who are speaking at the moment
	QStringList speaking() const;

signals:
	void captionChanged(const LiveTranslate::Caption &caption);
	void audioReceived(quint64 captionID, const QByteArray &pcm);
	void audioSent(double seconds);
	void audioGenerated(double seconds);
	void utterancesSkipped(int count);
	/// There is a problem that might be temporary
	void warning(const QString &message);
	/// The service declined the very first session, so that there is no point in trying again
	void rejected(const QString &reason);

private:
	struct Utterance {
		quint32 session = 0;
		QString speaker;
		qint64 start = 0;
		/// Audio that hasn't been passed to a lane yet
		QByteArray pcm;
		bool ended = false;
		/// If set, its corrected source is translated instead of the audio
		std::optional< Caption > caption;
		QString source;
		Lane *lane = nullptr;
	};
	struct Speaker {
		std::unique_ptr< SpeechStream > stream;
		std::shared_ptr< Utterance > utterance;
	};

	void createLane();
	void handleFailure(Lane *lane, const QString &reason, bool isRejection);
	void process(quint32 session, const SpeechStream::Result &result, qint64 now);
	void assignLanes(qint64 now);
	void connectLanes(qint64 now);
	void dropWaiting(qint64 now);

	const SessionConfig m_config;
	const int m_maxLanes;
	const float m_threshold;
	const bool m_keepAvailable;
	const SpeakerName m_speakerName;
	/// Only used for its properties
	const std::unique_ptr< Protocol > m_protocol;

	/// Whether the service accepted at least one session
	bool m_wasAccepted = false;
	QList< Lane * > m_lanes;
	std::unordered_map< quint32, Speaker > m_speakers;
	/// Utterances that no lane is available for yet
	QList< std::shared_ptr< Utterance > > m_waiting;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_INTERPRETER_H_
