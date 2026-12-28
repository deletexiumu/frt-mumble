// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_LANE_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_LANE_H_

#include "Protocol.h"
#include "WebSocketClient.h"

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>

#include <memory>
#include <optional>

namespace LiveTranslate {

/// The session ID of the user of this client. The server never assigns it.
constexpr quint32 OWN_SESSION = 0;

struct Caption {
	quint64 id      = 0;
	quint32 session = 0;
	QString speaker;
	/// The language that is translated into unless the model decides on its own
	QString language;
	/// Milliseconds since the epoch
	qint64 start = 0;
	QString source;
	QString target;
	bool final = false;
	/// Whether the user corrected the translation
	bool edited = false;
};

/// A connection to the translation service. It handles one utterance at a time, so that the translation can always be
/// attributed to its speaker.
class Lane : public QObject {
	Q_OBJECT
public:
	explicit Lane(const SessionConfig &config, QObject *parent = nullptr);

	/// Establishes the connection unless there already is one
	void connectToService();

	/// Must only be called if the lane is idle and ready
	void begin(quint32 session, const QString &speaker, qint64 start);
	void write(const QByteArray &pcm);
	/// Translates the corrected source of a caption instead of speech. The same applies as to begin().
	void translateText(const Caption &caption, const QString &source);
	void end();

	/// Has to be called regularly
	void poll(qint64 now);

	/// Whether a new utterance can begin
	bool isIdle() const { return m_phase == Phase::Idle; }
	bool isReady() const { return m_ready; }
	bool isConnecting() const { return m_socket && !m_ready; }
	/// Whether something arrived a moment ago, so that a transcript might still follow
	bool isRecent(qint64 now) const;
	/// Whether text that arrives from now on can't belong to the previous utterance anymore
	bool isSettled(qint64 now) const;
	/// Whether the last attempt to connect failed or the connection broke down
	bool hasFailed() const { return m_failures > 0; }
	/// Whether it is too early for another attempt
	bool isBackingOff(qint64 now) const { return now < m_retryAt; }
	/// The speaker of the current or the last utterance
	quint32 session() const { return m_session; }

signals:
	void ready();
	void captionChanged(const LiveTranslate::Caption &caption);
	void audioSent(qsizetype bytes);
	void audioReceived(quint64 captionID, const QByteArray &pcm);
	/// Reports how much audio the service generated, including what is not of interest
	void audioGenerated(qsizetype bytes);
	/// The service reported a problem that doesn't affect the connection
	void warning(const QString &message);
	/// The connection was lost or couldn't be established. The current utterance has been abandoned.
	///
	/// @param rejected Whether the service declined the session, so that there is no point in trying again
	void failed(const QString &reason, bool rejected);

private:
	enum class Phase { Idle, Speaking, Finishing };

	void startUtterance(quint32 session, const QString &speaker, qint64 start);
	void disconnectFromService();
	void send(const QList< QByteArray > &messages);
	void setReady();
	void handleMessage(const QByteArray &message);
	void handleEvent(const ServerEvent &event);
	void handleClosed(int code, const QString &reason);

	/// @param isAnswer Whether the service reacted to the utterance
	void noteActivity(bool isAnswer);
	void handleAudio(const QByteArray &pcm);
	Caption &currentCaption();
	void appendSource(const ServerEvent &event);
	void finishCaption();
	void finishUtterance();
	/// Finishes the utterance if the service didn't complete it in time
	void abandonUtterance();

	const SessionConfig m_config;
	const std::unique_ptr< Protocol > m_protocol;

	WebSocketClient *m_socket = nullptr;
	bool m_ready              = false;
	bool m_goingAway          = false;
	int m_utterances          = 0;
	qint64 m_connectedAt      = 0;
	/// Consecutive failures
	int m_failures   = 0;
	qint64 m_retryAt = 0;
	/// Whether the current session translated anything
	bool m_wasUseful = false;

	Phase m_phase       = Phase::Idle;
	quint32 m_session   = 0;
	qint64 m_start      = 0;
	qint64 m_finishedAt = 0;
	/// Time of the last event that concerns the current utterance
	qint64 m_lastEvent = 0;
	/// Duration of the silence at the end of the spoken translation
	int m_silentMs = 0;
	/// Duration of the audio that was sent for the current utterance
	qint64 m_sentMs = 0;
	/// The point in time up to which silence has been sent after the utterance
	qint64 m_silenceUntil = 0;
	bool m_turnComplete   = false;
	bool m_gotEvents      = false;
	/// Consecutive utterances without any reaction
	int m_unanswered = 0;
	QString m_speaker;
	/// The first one of possibly several streams that carry the translation
	QString m_targetStream;

	/// What the caption looked like before it was translated once more. Is restored if that fails.
	std::optional< Caption > m_original;
	/// The most recent captions, as transcripts may arrive late. The last one is the current one unless it is final.
	QList< Caption > m_captions;
	/// Maps the IDs that the service assigned to the IDs of the captions
	QHash< QString, quint64 > m_items;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_LANE_H_
