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
	// The level stays up this long after a peak before it falls, so that the gain doesn't follow single waves.
	constexpr float HOLD_SECONDS = 0.01f;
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
} // namespace

void PeakFollower::setSampleRate(unsigned int sampleRate) {
	if (sampleRate == m_sampleRate || sampleRate == 0) {
		return;
	}
	m_sampleRate  = sampleRate;
	m_holdSamples = static_cast< unsigned int >(HOLD_SECONDS * static_cast< float >(sampleRate));
	m_release     = std::exp(-1.0f / (RELEASE_SECONDS * static_cast< float >(sampleRate)));
}

float PeakFollower::gain(float peak, float limit) {
	if (peak >= m_envelope) {
		m_envelope = peak;
		m_holdLeft = m_holdSamples;
	} else if (m_holdLeft > 0) {
		--m_holdLeft;
	} else {
		m_envelope = std::max(peak, m_envelope * m_release);
	}
	return m_envelope > limit ? limit / m_envelope : 1.0f;
}

void PeakFollower::reset() {
	m_envelope = 0.0f;
	m_holdLeft = 0;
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
	m_follower.setSampleRate(sampleRate);
	const unsigned int blockFrames = std::max(1u, sampleRate / 100);
	const float smoothing          = 1.0f - std::exp(-1.0f / (LOUDNESS_SECONDS * static_cast< float >(sampleRate)));
	float peakLimit                = toLinear(m_usualPeak.db() + PEAK_MARGIN_DB);
	float loudnessLimit            = toLinear(m_usualLoudness.db() + LOUDNESS_MARGIN_DB);

	for (unsigned int i = 0; i < frames; ++i) {
		float *frame     = samples + static_cast< std::size_t >(i) * channels;
		const float peak = framePeak(frame, channels);
		m_meanSquare += smoothing * (peak * peak - m_meanSquare);

		m_lastGain = m_follower.gain(peak, peakLimit);
		if (m_meanSquare > loudnessLimit * loudnessLimit) {
			m_lastGain = std::min(m_lastGain, loudnessLimit / std::sqrt(m_meanSquare));
		}
		if (m_lastGain < 1.0f) {
			for (unsigned int c = 0; c < channels; ++c) {
				frame[c] *= m_lastGain;
			}
		}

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

void SpikeGuard::reset() {
	m_follower.reset();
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
	m_follower.setSampleRate(sampleRate);
	for (unsigned int i = 0; i < frames; ++i) {
		float *frame = samples + static_cast< std::size_t >(i) * channels;
		m_lastGain   = m_follower.gain(framePeak(frame, channels), ceiling);
		if (m_lastGain < 1.0f) {
			for (unsigned int c = 0; c < channels; ++c) {
				frame[c] *= m_lastGain;
			}
		}
	}
}

void OutputLimiter::reset() {
	m_follower.reset();
	m_lastGain = 1.0f;
}

} // namespace HearingProtection
