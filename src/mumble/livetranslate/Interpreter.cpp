// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Interpreter.h"

#include <algorithm>
#include <limits>

namespace LiveTranslate {

namespace {
	constexpr int MAX_UTTERANCE_MS           = 20 * 1000;
	constexpr qint64 MAX_WAITING_SECONDS     = 30;
	constexpr qint64 SPEAKER_EXPIRATION_MS   = 60 * 1000;
	constexpr double OUTPUT_BYTES_PER_SECOND = 24000 * sizeof(qint16);
	constexpr qint64 BYTES_PER_SAMPLE        = 2;
} // namespace

Interpreter::Interpreter(const SessionConfig &config, const Options &options, SpeakerName speakerName, QObject *parent)
	: QObject(parent), m_config(config), m_maxLanes(options.maxLanes), m_threshold(options.threshold),
	  m_keepAvailable(options.keepAvailable), m_speakerName(std::move(speakerName)),
	  m_protocol(Protocol::create(config)) {
}

void Interpreter::connectToService() {
	if (m_lanes.isEmpty()) {
		createLane();
	}
	m_lanes.first()->connectToService();
}

void Interpreter::addAudio(const AudioTap::Block &block, qint64 now) {
	Speaker &speaker = m_speakers[block.session];
	if (!speaker.stream) {
		const bool canCut = m_threshold > 0 && !m_protocol->isStreaming();
		speaker.stream =
			std::make_unique< SpeechStream >(m_protocol->inputRate(), m_threshold, canCut ? MAX_UTTERANCE_MS : 0);
	}
	process(block.session, speaker.stream->push(block.samples, block.sampleRate, now), now);
}

void Interpreter::endSpeech(quint32 session, qint64 now) {
	const auto it = m_speakers.find(session);
	if (it != m_speakers.end()) {
		process(session, it->second.stream->poll(std::numeric_limits< qint64 >::max()), now);
	}
}

void Interpreter::translateText(const Caption &caption, const QString &source, qint64 now) {
	const auto utterance = std::make_shared< Utterance >();
	utterance->session   = caption.session;
	utterance->start     = now;
	utterance->ended     = true;
	utterance->caption   = caption;
	utterance->source    = source;
	m_waiting.append(utterance);
}

void Interpreter::tick(qint64 now) {
	for (auto it = m_speakers.begin(); it != m_speakers.end();) {
		process(it->first, it->second.stream->poll(now), now);
		it = now - it->second.stream->lastAudio() > SPEAKER_EXPIRATION_MS ? m_speakers.erase(it) : std::next(it);
	}

	assignLanes(now);
	connectLanes(now);
	dropWaiting(now);
	for (Lane *lane : m_lanes) {
		lane->poll(now);
	}
}

bool Interpreter::isBusy(qint64 now) const {
	return !m_waiting.isEmpty() || std::any_of(m_lanes.begin(), m_lanes.end(), [now](const Lane *lane) {
		return !lane->isIdle() || lane->isRecent(now);
	});
}

bool Interpreter::isWorking() const {
	// A lane that isn't connected because it isn't needed at the moment is fine, too
	return m_wasAccepted && std::any_of(m_lanes.begin(), m_lanes.end(), [](const Lane *lane) {
			   return lane->isReady() || !lane->hasFailed();
		   });
}

QStringList Interpreter::speaking() const {
	QStringList names;
	for (const auto &[session, speaker] : m_speakers) {
		if (speaker.stream->isSpeaking()) {
			names << m_speakerName(session);
		}
	}
	return names;
}

void Interpreter::createLane() {
	Lane *lane = new Lane(m_config, this);
	m_lanes.append(lane);

	connect(lane, &Lane::ready, this, [this]() { m_wasAccepted = true; });
	connect(lane, &Lane::warning, this, &Interpreter::warning);
	connect(lane, &Lane::audioSent, this, [this](qsizetype bytes) {
		emit audioSent(static_cast< double >(bytes)
					   / static_cast< double >(m_protocol->inputRate() * BYTES_PER_SAMPLE));
	});
	connect(lane, &Lane::captionChanged, this, &Interpreter::captionChanged);
	connect(lane, &Lane::audioReceived, this, &Interpreter::audioReceived);
	connect(lane, &Lane::audioGenerated, this,
			[this](qsizetype bytes) { emit audioGenerated(static_cast< double >(bytes) / OUTPUT_BYTES_PER_SECOND); });
	connect(lane, &Lane::failed, this,
			[this, lane](const QString &reason, bool isRejection) { handleFailure(lane, reason, isRejection); });
}

void Interpreter::handleFailure(Lane *lane, const QString &reason, bool isRejection) {
	qWarning("LiveTranslate: %s", qUtf8Printable(reason));

	if (isRejection && !m_wasAccepted) {
		emit rejected(reason);
		return;
	}
	emit warning(reason);

	for (auto &entry : m_speakers) {
		const std::shared_ptr< Utterance > &utterance = entry.second.utterance;
		if (utterance && utterance->lane == lane) {
			// Continue with what is still to come
			utterance->lane = nullptr;
			m_waiting.prepend(utterance);
		}
	}
}

void Interpreter::process(quint32 session, const SpeechStream::Result &result, qint64 now) {
	std::shared_ptr< Utterance > &utterance = m_speakers[session].utterance;

	if (result.started) {
		utterance          = std::make_shared< Utterance >();
		utterance->session = session;
		utterance->speaker = m_speakerName(session);
		utterance->start   = now;
		m_waiting.append(utterance);
	}
	if (!utterance) {
		return;
	}

	if (utterance->lane) {
		utterance->lane->write(result.pcm);
	} else {
		utterance->pcm += result.pcm;
	}

	if (result.ended) {
		utterance->ended = true;
		if (utterance->lane) {
			utterance->lane->end();
		}
		utterance.reset();
	}
}

void Interpreter::assignLanes(qint64 now) {
	while (!m_waiting.isEmpty()) {
		const std::shared_ptr< Utterance > utterance = m_waiting.first();

		Lane *best         = nullptr;
		int bestPreference = 0;
		bool canExpand     = m_lanes.size() < m_maxLanes;
		for (Lane *lane : m_lanes) {
			if (!lane->isReady()) {
				canExpand |= !lane->hasFailed();
				continue;
			}
			if (!lane->isIdle()) {
				continue;
			}
			// Staying with the same speaker lets the service make use of the context. Text that arrives late might be
			// mistaken for that of another speaker.
			const int preference = lane->session() == utterance->session ? 3 : lane->isSettled(now) ? 2 : 1;
			if (preference > bestPreference) {
				best           = lane;
				bestPreference = preference;
			}
		}
		if (!best || (bestPreference == 1 && canExpand)) {
			break;
		}

		m_waiting.removeFirst();
		if (utterance->caption) {
			best->translateText(*utterance->caption, utterance->source);
			continue;
		}
		best->begin(utterance->session, utterance->speaker, utterance->start);
		best->write(utterance->pcm);
		utterance->pcm.clear();
		if (utterance->ended) {
			best->end();
		} else {
			utterance->lane = best;
		}
	}
}

void Interpreter::connectLanes(qint64 now) {
	const bool isUnavailable = !m_lanes.isEmpty() && std::all_of(m_lanes.begin(), m_lanes.end(), [](const Lane *lane) {
		return !lane->isReady() && lane->hasFailed();
	});
	// Keep trying in order to notice when the service is available again
	qsizetype needed = qMax< qsizetype >(m_waiting.size(), isUnavailable && m_keepAvailable ? 1 : 0);

	for (Lane *lane : m_lanes) {
		if (lane->isConnecting()) {
			--needed;
		}
	}
	for (Lane *lane : m_lanes) {
		if (needed > 0 && !lane->isReady() && !lane->isConnecting() && !lane->isBackingOff(now)) {
			lane->connectToService();
			--needed;
		}
	}
	while (needed > 0 && m_lanes.size() < m_maxLanes && !isUnavailable) {
		createLane();
		m_lanes.last()->connectToService();
		--needed;
	}
}

void Interpreter::dropWaiting(qint64 now) {
	// A translation that is far behind is of no use
	qsizetype skipped = m_waiting.removeIf([now](const std::shared_ptr< Utterance > &utterance) {
		return utterance->ended && !utterance->caption && now - utterance->start > MAX_WAITING_SECONDS * 1000;
	});

	qint64 waitingBytes = 0;
	for (qsizetype i = m_waiting.size() - 1; i >= 0; --i) {
		waitingBytes += m_waiting[i]->pcm.size();
		if (waitingBytes > MAX_WAITING_SECONDS * m_protocol->inputRate() * BYTES_PER_SAMPLE) {
			m_waiting[i]->pcm.clear();
			if (m_waiting[i]->ended) {
				m_waiting.removeAt(i);
			}
			++skipped;
		}
	}

	if (skipped > 0) {
		emit utterancesSkipped(static_cast< int >(skipped));
	}
}

} // namespace LiveTranslate
