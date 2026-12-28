// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Lane.h"

#include <QtCore/QDateTime>

#include <algorithm>

namespace LiveTranslate {

namespace {
	/// Some self-hosted servers never confirm the configuration of the session
	constexpr int READY_FALLBACK_MS = 3000;
	/// Sessions are renewed after that time or number of utterances. The context grows with each utterance, which
	/// makes the service slower and more expensive.
	constexpr int MAX_SESSION_MS = 10 * 60 * 1000;
	constexpr int MAX_UTTERANCES = 40;

	constexpr int TURN_TIMEOUT_MS = 10 * 1000;
	/// Time without news after which a continuous translation is regarded as complete
	constexpr int QUIET_MS              = 2000;
	constexpr int QUIET_AFTER_TURN_MS   = 600;
	constexpr int QUIET_WITHOUT_TEXT_MS = 5000;
	/// Limit, in addition to the duration of the utterance, in case that the audio of a continuous translation never
	/// becomes silent
	constexpr int MAX_FINISHING_MS = 30 * 1000;
	/// Longer pauses in the spoken translation are shortened. The end is not cut off entirely, as some audio devices
	/// swallow the last moments.
	constexpr int MAX_SILENCE_MS = 500;
	/// Peak below which the spoken translation is regarded as silent
	constexpr int SILENCE_PEAK          = 100;
	constexpr int OUTPUT_SAMPLES_PER_MS = 24;
	/// Time after which a continuous translation doesn't produce any more stragglers
	constexpr int SETTLE_MS = 3000;
	/// Closing a session within that time without having translated anything counts as a failure
	constexpr int MIN_SESSION_MS         = 5000;
	constexpr int CHUNK_MS               = 200;
	constexpr int MIN_RETRY_MS           = 500;
	constexpr int MAX_RETRY_MS           = 15 * 1000;
	constexpr qsizetype RECENT_CAPTIONS  = 8;
	constexpr qsizetype LONG_CAPTION     = 60;
	constexpr int HTTP_TIMEOUT           = 408;
	constexpr int HTTP_TOO_MANY_REQUESTS = 429;

	quint64 nextCaptionID() {
		// Based on the time, so that IDs don't repeat after a restart while a web page is still open
		static quint64 id = static_cast< quint64 >(QDateTime::currentMSecsSinceEpoch());
		return ++id;
	}

	bool endsSentence(const QString &text) {
		static const QString marks = QStringLiteral(".!?。！？…");
		return !text.isEmpty() && marks.contains(text.back());
	}
} // namespace

Lane::Lane(const SessionConfig &config, QObject *parent)
	: QObject(parent), m_config(config), m_protocol(Protocol::create(config)) {
}

void Lane::connectToService() {
	if (m_socket) {
		return;
	}

	m_goingAway   = false;
	m_wasUseful   = false;
	m_utterances  = 0;
	m_connectedAt = 0;

	m_socket = new WebSocketClient(this);
	connect(m_socket, &WebSocketClient::opened, this, [this]() {
		m_connectedAt = QDateTime::currentMSecsSinceEpoch();
		for (const QByteArray &message : m_protocol->open()) {
			m_socket->sendText(message);
		}
	});
	connect(m_socket, &WebSocketClient::messageReceived, this, &Lane::handleMessage);
	connect(m_socket, &WebSocketClient::closed, this, &Lane::handleClosed);
	m_socket->open(m_protocol->url(), m_protocol->headers());
}

void Lane::disconnectFromService() {
	if (m_socket) {
		m_socket->disconnect(this);
		m_socket->close();
		m_socket->deleteLater();
		m_socket = nullptr;
	}
	m_ready = false;
	m_items.clear();
}

void Lane::startUtterance(quint32 session, const QString &speaker, qint64 start) {
	m_phase        = Phase::Speaking;
	m_session      = session;
	m_speaker      = speaker;
	m_start        = start;
	m_lastEvent    = QDateTime::currentMSecsSinceEpoch();
	m_turnComplete = false;
	m_gotEvents    = false;
	m_silentMs     = MAX_SILENCE_MS;
	m_sentMs       = 0;
	++m_utterances;
}

void Lane::begin(quint32 session, const QString &speaker, qint64 start) {
	startUtterance(session, speaker, start);
	send(m_protocol->beginSpeech());
	// Shows that somebody is speaking before there is any text
	emit captionChanged(currentCaption());
}

void Lane::write(const QByteArray &pcm) {
	const qsizetype chunkSize = static_cast< qsizetype >(m_protocol->inputRate() * CHUNK_MS / 1000 * sizeof(qint16));
	for (qsizetype offset = 0; offset < pcm.size(); offset += chunkSize) {
		send({ m_protocol->audio(pcm.mid(offset, chunkSize)) });
	}
	m_sentMs += pcm.size() * 1000 / static_cast< qint64 >(m_protocol->inputRate() * sizeof(qint16));
	emit audioSent(pcm.size());
}

void Lane::end() {
	const unsigned int silentSamples =
		m_protocol->inputRate() * static_cast< unsigned int >(m_protocol->trailingSilenceMs()) / 1000;
	write(QByteArray(static_cast< qsizetype >(silentSamples * sizeof(qint16)), '\0'));
	send(m_protocol->endSpeech());

	m_phase        = Phase::Finishing;
	m_finishedAt   = QDateTime::currentMSecsSinceEpoch();
	m_silenceUntil = m_finishedAt;
	m_turnComplete = false;
}

void Lane::translateText(const Caption &caption, const QString &source) {
	startUtterance(caption.session, caption.speaker, caption.start);

	Caption next  = caption;
	next.language = m_config.targetLanguage;
	next.source   = source;
	next.target   = QString();
	next.final    = false;
	next.edited   = false;
	m_original    = caption;
	m_captions.append(next);
	emit captionChanged(next);

	send(m_protocol->translateText(source));
	m_phase      = Phase::Finishing;
	m_finishedAt = QDateTime::currentMSecsSinceEpoch();
}

void Lane::poll(qint64 now) {
	if (m_socket && !m_ready) {
		if (m_connectedAt > 0 && now - m_connectedAt > READY_FALLBACK_MS) {
			setReady();
		}
		return;
	}

	if (m_phase == Phase::Finishing) {
		if (!m_protocol->hasTurns()) {
			// The model only proceeds while it receives audio
			const qint64 duration = std::clamp< qint64 >(now - m_silenceUntil, 0, 1000);
			const qint64 samples  = duration * m_protocol->inputRate() / 1000;
			m_silenceUntil        = now;
			send({ m_protocol->audio(QByteArray(samples * static_cast< qint64 >(sizeof(qint16)), '\0')) });
			emit audioSent(samples * static_cast< qint64 >(sizeof(qint16)));
		}

		const qint64 quiet = now - qMax(m_lastEvent, m_finishedAt);
		if (m_protocol->isStreaming()) {
			const bool hasText = !m_captions.isEmpty() && !m_captions.last().target.isEmpty();
			if (now - m_finishedAt >= MAX_FINISHING_MS + m_sentMs) {
				// The model might be repeating itself endlessly. None of that must reach the next utterance.
				disconnectFromService();
				finishUtterance();
			} else if (quiet >= (m_turnComplete ? QUIET_AFTER_TURN_MS : hasText ? QUIET_MS : QUIET_WITHOUT_TEXT_MS)) {
				if (m_gotEvents) {
					finishUtterance();
				} else {
					abandonUtterance();
				}
			}
		} else if (quiet >= TURN_TIMEOUT_MS) {
			abandonUtterance();
		}
	} else if (m_phase == Phase::Idle && m_socket) {
		if (m_goingAway || m_utterances >= MAX_UTTERANCES || now - m_connectedAt > MAX_SESSION_MS
			|| now - qMax(m_lastEvent, m_connectedAt) > m_protocol->idleTimeoutMs()) {
			disconnectFromService();
			// The session was fine until the end
			m_failures = 0;
		}
	}
}

bool Lane::isRecent(qint64 now) const {
	return m_socket && now - m_lastEvent < SETTLE_MS;
}

bool Lane::isSettled(qint64 now) const {
	return !m_protocol->isStreaming() || now - m_lastEvent >= SETTLE_MS;
}

void Lane::send(const QList< QByteArray > &messages) {
	for (const QByteArray &message : messages) {
		m_socket->sendText(message);
	}
}

void Lane::setReady() {
	if (m_ready) {
		return;
	}
	m_ready = true;
	emit ready();
}

void Lane::handleMessage(const QByteArray &message) {
	for (const ServerEvent &event : m_protocol->parse(message)) {
		handleEvent(event);
		if (!m_socket) {
			// The event ended the session
			return;
		}
	}
}

void Lane::handleEvent(const ServerEvent &event) {
	using Type = ServerEvent::Type;

	// Audio needs a closer look, as it might be silent
	if (event.type != Type::Ready && event.type != Type::GoAway && event.type != Type::Audio) {
		noteActivity(event.type != Type::Error);
	}

	switch (event.type) {
		case Type::Ready:
			setReady();
			break;
		case Type::GoAway:
			m_goingAway = true;
			break;
		case Type::Item:
			if (m_phase != Phase::Idle && !event.item.isEmpty()) {
				m_items.insert(event.item, currentCaption().id);
			}
			break;
		case Type::SourceDelta:
		case Type::SourceSnapshot:
			appendSource(event);
			break;
		case Type::TargetDelta:
		case Type::TargetSnapshot: {
			if (m_phase == Phase::Idle && m_captions.isEmpty()) {
				break;
			}
			// Some services send the same text under several names
			if (m_targetStream.isEmpty()) {
				m_targetStream = event.stream;
			} else if (m_targetStream != event.stream) {
				break;
			}
			// Text that arrives after the utterance was regarded as complete belongs to its last caption
			Caption &caption = m_phase == Phase::Idle ? m_captions.last() : currentCaption();
			caption.target   = event.type == Type::TargetDelta ? caption.target + event.text : event.text;
			emit captionChanged(caption);
			// The user might want to play the translation of what they said themselves as a whole
			if (!m_protocol->hasTurns() && m_session != OWN_SESSION && caption.target.size() >= LONG_CAPTION
				&& endsSentence(caption.target)) {
				finishCaption();
			}
			break;
		}
		case Type::Audio:
			handleAudio(event.audio);
			break;
		case Type::TurnComplete:
			if (m_phase == Phase::Idle) {
				break;
			}
			m_turnComplete = true;
			if (m_phase == Phase::Finishing && !m_protocol->isStreaming()) {
				finishUtterance();
			} else {
				finishCaption();
			}
			break;
		case Type::Error:
			if (!m_ready) {
				handleClosed(0, event.text);
			} else {
				emit warning(event.text);
				if (m_phase == Phase::Finishing && !m_protocol->isStreaming()) {
					finishUtterance();
				}
			}
			break;
	}
}

void Lane::noteActivity(bool isAnswer) {
	m_lastEvent = QDateTime::currentMSecsSinceEpoch();
	if (m_phase != Phase::Idle && isAnswer) {
		m_gotEvents  = true;
		m_wasUseful  = true;
		m_unanswered = 0;
		m_failures   = 0;
	}
}

void Lane::handleAudio(const QByteArray &pcm) {
	emit audioGenerated(pcm.size());

	const qint16 *samples = reinterpret_cast< const qint16 * >(pcm.constData());
	const qsizetype count = pcm.size() / static_cast< qsizetype >(sizeof(qint16));
	const bool isSilent   = std::all_of(samples, samples + count,
                                      [](qint16 sample) { return sample > -SILENCE_PEAK && sample < SILENCE_PEAK; });
	if (isSilent) {
		if (m_silentMs >= MAX_SILENCE_MS) {
			return;
		}
		m_silentMs += static_cast< int >(count / OUTPUT_SAMPLES_PER_MS);
	} else {
		m_silentMs = 0;
		noteActivity(true);
	}

	if (m_config.wantAudio && !m_captions.isEmpty()) {
		emit audioReceived(m_captions.last().id, pcm);
	}
}

void Lane::handleClosed(int code, const QString &reason) {
	const bool wasReady = m_ready;
	const bool wasIdle  = isIdle();

	disconnectFromService();
	finishUtterance();
	m_targetStream.clear();

	if (wasReady && wasIdle && (m_wasUseful || QDateTime::currentMSecsSinceEpoch() - m_connectedAt >= MIN_SESSION_MS)) {
		// The service ended a session that isn't in use. The next utterance starts a new one.
		m_failures = 0;
		return;
	}

	const bool isTransient = code == WebSocketClient::ABNORMAL_CLOSURE || code == HTTP_TIMEOUT
							 || code == HTTP_TOO_MANY_REQUESTS || (code >= 500 && code < 600) || code == 1001
							 || (code >= 1011 && code <= 1013);

	m_retryAt = QDateTime::currentMSecsSinceEpoch() + qMin(MIN_RETRY_MS << qMin(m_failures, 5), MAX_RETRY_MS);
	++m_failures;
	emit failed(reason.isEmpty() ? tr("The connection was closed (code %1)").arg(code) : reason,
				!wasReady && !isTransient);
}

Caption &Lane::currentCaption() {
	if (m_captions.isEmpty() || m_captions.last().final) {
		Caption caption;
		caption.id       = nextCaptionID();
		caption.session  = m_session;
		caption.speaker  = m_speaker;
		caption.language = m_config.targetLanguage;
		// If the utterance has been split, the start of this part is unknown
		caption.start =
			m_captions.isEmpty() || m_captions.last().start < m_start ? m_start : QDateTime::currentMSecsSinceEpoch();
		m_captions.append(caption);
		if (m_captions.size() > RECENT_CAPTIONS) {
			m_captions.removeFirst();
		}
	}
	return m_captions.last();
}

void Lane::appendSource(const ServerEvent &event) {
	Caption *caption = nullptr;
	if (m_items.contains(event.item)) {
		for (Caption &candidate : m_captions) {
			if (candidate.id == m_items.value(event.item)) {
				caption = &candidate;
			}
		}
	} else if (m_phase != Phase::Idle) {
		caption = &currentCaption();
	} else if (!m_captions.isEmpty()) {
		caption = &m_captions.last();
	}
	if (!caption) {
		return;
	}
	if (!event.item.isEmpty()) {
		m_items.insert(event.item, caption->id);
	}

	caption->source = event.type == ServerEvent::Type::SourceDelta ? caption->source + event.text : event.text;
	emit captionChanged(*caption);
}

void Lane::finishCaption() {
	if (!m_captions.isEmpty() && !m_captions.last().final) {
		if (m_original && m_captions.last().target.trimmed().isEmpty()) {
			m_captions.last() = *m_original;
			emit warning(tr("The corrected text could not be translated"));
		}
		m_original.reset();
		m_captions.last().final = true;
		emit captionChanged(m_captions.last());
	}
}

void Lane::abandonUtterance() {
	// An answer that is still to come would be mistaken for the one to the next utterance. Besides, the connection
	// might be dead.
	disconnectFromService();
	finishUtterance();

	// A single one might just have been noise
	if (!m_gotEvents && ++m_unanswered >= 2) {
		emit warning(tr("The service doesn't answer"));
	}
}

void Lane::finishUtterance() {
	m_phase = Phase::Idle;
	finishCaption();
}

} // namespace LiveTranslate
