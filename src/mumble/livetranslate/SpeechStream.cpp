// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "SpeechStream.h"

#include <algorithm>
#include <cmath>

namespace LiveTranslate {

namespace {
	constexpr int FRAME_MS   = 20;
	constexpr int LEAD_IN_MS = 300;
	/// Voiced audio that is required to start an utterance. Filters out clicks.
	constexpr int ONSET_MS = 60;
	/// Silence that ends an utterance
	constexpr int PAUSE_MS = 700;
	/// Silence that ends an utterance which has become long
	constexpr int SHORT_PAUSE_MS = 200;
	/// Time without any audio after which the speaker is regarded as no longer transmitting
	constexpr int GONE_MS = 300;
} // namespace

SpeechStream::SpeechStream(unsigned int outputRate, float threshold, int maxUtteranceMs)
	: m_outputRate(outputRate), m_threshold(threshold), m_maxUtteranceMs(maxUtteranceMs),
	  m_frameSize(outputRate * FRAME_MS / 1000) {
}

SpeechStream::~SpeechStream() {
	if (m_resampler) {
		speex_resampler_destroy(m_resampler);
	}
}

SpeechStream::Result SpeechStream::push(const std::vector< float > &samples, unsigned int sampleRate, qint64 nowMs) {
	Result result;
	m_lastAudio = nowMs;

	if (samples.empty() || sampleRate == 0) {
		return result;
	}

	if (sampleRate != m_inputRate) {
		if (m_resampler) {
			speex_resampler_destroy(m_resampler);
			m_resampler = nullptr;
		}
		m_inputRate = sampleRate;
		if (sampleRate != m_outputRate) {
			int error   = 0;
			m_resampler = speex_resampler_init(1, sampleRate, m_outputRate, 3, &error);
		}
	}

	if (m_resampler) {
		spx_uint32_t inLength  = static_cast< spx_uint32_t >(samples.size());
		spx_uint32_t outLength = static_cast< spx_uint32_t >(samples.size() * m_outputRate / sampleRate + 16);

		const std::size_t offset = m_pending.size();
		m_pending.resize(offset + outLength);
		speex_resampler_process_float(m_resampler, 0, samples.data(), &inLength, m_pending.data() + offset, &outLength);
		m_pending.resize(offset + outLength);
	} else {
		m_pending.insert(m_pending.end(), samples.begin(), samples.end());
	}

	std::size_t consumed = 0;
	// The caller can only handle one boundary at a time. Whatever follows the end of an utterance is kept for the next
	// call.
	while (!result.ended && m_pending.size() - consumed >= m_frameSize) {
		processFrame(m_pending.data() + consumed, result);
		consumed += m_frameSize;
	}
	m_pending.erase(m_pending.begin(), m_pending.begin() + static_cast< std::ptrdiff_t >(consumed));

	return result;
}

SpeechStream::Result SpeechStream::poll(qint64 nowMs) {
	Result result;
	if (nowMs - m_lastAudio < GONE_MS) {
		return result;
	}

	m_pending.clear();
	m_leadIn.clear();
	m_voicedMs = 0;
	if (m_speaking) {
		finish(result);
	}
	return result;
}

bool SpeechStream::isSpeaking() const {
	return m_speaking;
}

qint64 SpeechStream::lastAudio() const {
	return m_lastAudio;
}

void SpeechStream::processFrame(const float *frame, Result &result) {
	float power = 0;
	QByteArray pcm(static_cast< qsizetype >(m_frameSize * sizeof(qint16)), Qt::Uninitialized);
	qint16 *out = reinterpret_cast< qint16 * >(pcm.data());
	for (std::size_t i = 0; i < m_frameSize; ++i) {
		power += frame[i] * frame[i];
		out[i] = static_cast< qint16 >(std::clamp(frame[i], -1.0f, 1.0f) * 32767.0f);
	}
	const bool voiced = std::sqrt(power / static_cast< float >(m_frameSize)) >= m_threshold;

	if (!m_speaking) {
		m_leadIn.push_back(pcm);
		if (m_leadIn.size() > LEAD_IN_MS / FRAME_MS) {
			m_leadIn.pop_front();
		}

		m_voicedMs = voiced ? m_voicedMs + FRAME_MS : 0;
		if (m_voicedMs < ONSET_MS) {
			return;
		}

		m_speaking     = true;
		m_silentMs     = 0;
		m_utteranceMs  = 0;
		result.started = true;
		for (const QByteArray &leadIn : m_leadIn) {
			result.pcm += leadIn;
		}
		m_leadIn.clear();
		return;
	}

	result.pcm += pcm;
	m_utteranceMs += FRAME_MS;
	m_silentMs = voiced ? 0 : m_silentMs + FRAME_MS;

	const bool isLong = m_maxUtteranceMs > 0 && m_utteranceMs >= m_maxUtteranceMs / 2;
	if (m_silentMs >= PAUSE_MS || (isLong && m_silentMs >= SHORT_PAUSE_MS)
		|| (m_maxUtteranceMs > 0 && m_utteranceMs >= m_maxUtteranceMs)) {
		finish(result);
	}
}

void SpeechStream::finish(Result &result) {
	result.ended = true;
	m_speaking   = false;
	m_voicedMs   = 0;
}

} // namespace LiveTranslate
