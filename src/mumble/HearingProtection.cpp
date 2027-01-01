// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "HearingProtection.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace HearingProtection {

namespace {
	// The gain stays down this long after a loud sample before it rises, so that it doesn't follow the waves of a low
	// voice.
	constexpr float HOLD_SECONDS = 0.02f;
	// Time constant of the recovery after a loud sound.
	constexpr float RELEASE_SECONDS = 0.08f;

	// Time constant of the loudness.
	constexpr float LOUDNESS_SECONDS = 0.05f;

	// Speed of the usual levels, per 10 ms. Up four times faster than down makes them settle where 80 % of the levels
	// are below.
	constexpr float USUAL_UP_DB           = 0.04f;
	constexpr float USUAL_DOWN_DB         = 0.01f;
	constexpr float USUAL_UP_FAR_ABOVE_DB = 0.0025f;
	constexpr float SPEAKING_DB           = -45.0f;
	constexpr float MIN_USUAL_DB          = -40.0f;
	constexpr float MAX_USUAL_DB          = -3.0f;

	float toLinear(float db) { return std::pow(10.0f, db / 20.0f); }
	float toDb(float linear) { return 20.0f * std::log10(std::max(linear, 1e-9f)); }

	float framePeak(const float *frame, unsigned int channels) {
		float peak = 0.0f;
		for (unsigned int c = 0; c < channels; ++c) {
			peak = std::max(peak, std::abs(frame[c]));
		}
		return peak;
	}

	float gainFor(float level, float limit) { return level > limit ? limit / level : 1.0f; }
} // namespace

void LookAheadGain::setFormat(unsigned int sampleRate, unsigned int channels) {
	if ((sampleRate == m_sampleRate && channels == m_channels) || sampleRate == 0 || channels == 0) {
		return;
	}
	m_sampleRate = sampleRate;
	m_channels   = channels;
	m_delayFrames =
		std::max(1u, static_cast< unsigned int >(std::lround(LOOKAHEAD_SECONDS * static_cast< float >(sampleRate))));
	m_holdSamples = static_cast< unsigned int >(HOLD_SECONDS * static_cast< float >(sampleRate));
	m_release     = std::exp(-1.0f / (RELEASE_SECONDS * static_cast< float >(sampleRate)));
	reset();
}

void LookAheadGain::reset() {
	m_minGains.assign(m_delayFrames + 1, 1.0f);
	m_minTimes.assign(m_delayFrames + 1, 0);
	m_minFront = 0;
	m_minCount = 0;
	m_time     = 0;
	m_held     = 1.0f;
	m_holdLeft = 0;
	m_gains.assign(m_delayFrames, 1.0f);
	m_gainSum = static_cast< double >(m_delayFrames);
	m_frames.assign(static_cast< std::size_t >(m_delayFrames) * m_channels, 0.0f);
	m_position = 0;
}

float LookAheadGain::windowMinimum(float needed) {
	const std::size_t capacity = m_minGains.size();
	while (m_minCount > 0 && m_minTimes[m_minFront] + m_delayFrames < m_time) {
		m_minFront = (m_minFront + 1) % capacity;
		--m_minCount;
	}
	while (m_minCount > 0 && m_minGains[(m_minFront + m_minCount - 1) % capacity] >= needed) {
		--m_minCount;
	}
	const std::size_t back = (m_minFront + m_minCount) % capacity;
	m_minGains[back]       = needed;
	m_minTimes[back]       = m_time;
	++m_minCount;
	++m_time;
	return m_minGains[m_minFront];
}

float LookAheadGain::process(float *frame, float needed) {
	// Every held gain is at most the gain needed by each frame of the last m_delayFrames + 1, so their mean over the
	// last m_delayFrames is at most the gain the delayed frame needs.
	const float lowest = windowMinimum(needed);
	float candidate    = m_held;
	if (m_holdLeft > 0) {
		--m_holdLeft;
	} else {
		candidate = 1.0f - (1.0f - m_held) * m_release;
	}
	if (lowest <= candidate) {
		m_held     = lowest;
		m_holdLeft = m_holdSamples;
	} else {
		m_held = candidate;
	}

	m_gainSum += static_cast< double >(m_held) - static_cast< double >(m_gains[m_position]);
	m_gains[m_position] = m_held;
	const float gain    = std::min(1.0f, static_cast< float >(m_gainSum / static_cast< double >(m_delayFrames)));

	float *delayed = m_frames.data() + static_cast< std::size_t >(m_position) * m_channels;
	for (unsigned int c = 0; c < m_channels; ++c) {
		const float newest = frame[c];
		frame[c]           = delayed[c] * gain;
		delayed[c]         = newest;
	}

	if (++m_position == m_delayFrames) {
		m_position = 0;
		// Keeps rounding errors of the running sum from adding up
		m_gainSum = 0.0;
		for (float held : m_gains) {
			m_gainSum += static_cast< double >(held);
		}
	}
	return gain;
}

void UsualLevel::update(float levelDb, float marginDb) {
	if (levelDb > m_db + marginDb) {
		m_db += USUAL_UP_FAR_ABOVE_DB;
	} else if (levelDb > m_db) {
		m_db += USUAL_UP_DB;
	} else {
		m_db -= USUAL_DOWN_DB;
	}
	m_db = std::clamp(m_db, MIN_USUAL_DB, MAX_USUAL_DB);
}

void SpikeGuard::process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate) {
	if (channels == 0 || sampleRate == 0) {
		return;
	}
	m_gain.setFormat(sampleRate, channels);
	const unsigned int blockFrames = std::max(1u, sampleRate / 100);
	const float smoothing          = 1.0f - std::exp(-1.0f / (LOUDNESS_SECONDS * static_cast< float >(sampleRate)));
	float peakLimit                = toLinear(m_usualPeak.db() + PEAK_MARGIN_DB);
	float loudnessLimit            = toLinear(m_usualLoudness.db() + LOUDNESS_MARGIN_DB);

	for (unsigned int i = 0; i < frames; ++i) {
		float *frame     = samples + static_cast< std::size_t >(i) * channels;
		const float peak = framePeak(frame, channels);
		m_meanSquare += smoothing * (peak * peak - m_meanSquare);

		const float needed = std::min(gainFor(peak, peakLimit), gainFor(std::sqrt(m_meanSquare), loudnessLimit));
		m_lastGain         = m_gain.process(frame, needed);

		m_blockPeak = std::max(m_blockPeak, peak);
		if (++m_blockFilled >= blockFrames) {
			const float blockPeakDb = toDb(m_blockPeak);
			if (blockPeakDb > SPEAKING_DB) {
				m_usualPeak.update(blockPeakDb, PEAK_MARGIN_DB);
				m_usualLoudness.update(toDb(std::sqrt(m_meanSquare)), LOUDNESS_MARGIN_DB);
				peakLimit     = toLinear(m_usualPeak.db() + PEAK_MARGIN_DB);
				loudnessLimit = toLinear(m_usualLoudness.db() + LOUDNESS_MARGIN_DB);
			}
			m_blockPeak   = 0.0f;
			m_blockFilled = 0;
		}
	}
}

void SpikeGuard::endOfSpeech() {
	m_gain.reset();
	m_lastGain = 1.0f;
}

void SpikeGuard::reset() {
	m_gain.reset();
	m_usualPeak.reset();
	m_usualLoudness.reset();
	m_meanSquare  = 0.0f;
	m_blockPeak   = 0.0f;
	m_blockFilled = 0;
	m_lastGain    = 1.0f;
}

void OutputLimiter::process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate,
							float ceiling) {
	if (channels == 0 || sampleRate == 0) {
		return;
	}
	m_gain.setFormat(sampleRate, channels);
	for (unsigned int i = 0; i < frames; ++i) {
		float *frame = samples + static_cast< std::size_t >(i) * channels;
		m_lastGain   = m_gain.process(frame, gainFor(framePeak(frame, channels), ceiling));
	}
}

void OutputLimiter::reset() {
	m_gain.reset();
	m_lastGain = 1.0f;
}

} // namespace HearingProtection
