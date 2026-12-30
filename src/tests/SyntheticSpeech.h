// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_TESTS_SYNTHETICSPEECH_H_
#define MUMBLE_TESTS_SYNTHETICSPEECH_H_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

/// Test signals that resemble speech, for tests of audio processing
namespace SyntheticSpeech {
constexpr unsigned int RATE = 48000;

using Signal = std::vector< float >;

/// Something with the rhythm and spectrum of speech: syllables of harmonic sounds with random pitch, loudness and
/// formants, separated by short and long pauses
inline Signal speech(unsigned int seed, double seconds, double talkShare = 1.0) {
	std::mt19937 random(seed);
	std::uniform_real_distribution< double > uniform(0.0, 1.0);

	Signal signal(static_cast< std::size_t >(seconds * RATE), 0.0f);
	std::size_t position = static_cast< std::size_t >(uniform(random) * 0.5 * RATE);
	while (position < signal.size()) {
		const bool talking  = uniform(random) < talkShare;
		const int syllables = 3 + static_cast< int >(uniform(random) * 8);
		for (int s = 0; s < syllables && position < signal.size(); ++s) {
			const std::size_t length = static_cast< std::size_t >((0.08 + 0.18 * uniform(random)) * RATE);
			const double pitch       = 100.0 + 140.0 * uniform(random);
			const double formant1    = 300.0 + 600.0 * uniform(random);
			const double formant2    = 900.0 + 1600.0 * uniform(random);
			const double loudness    = 0.05 + 0.25 * uniform(random);
			for (std::size_t i = 0; i < length && position + i < signal.size() && talking; ++i) {
				const double t        = static_cast< double >(i) / RATE;
				const double envelope = std::sin(M_PI * static_cast< double >(i) / static_cast< double >(length));
				double value          = 0;
				for (int h = 1; pitch * h < 6000.0; ++h) {
					const double f      = pitch * h;
					const double weight = 1.0 / (1.0 + std::pow((f - formant1) / 150.0, 2))
										  + 0.5 / (1.0 + std::pow((f - formant2) / 250.0, 2));
					value += weight * std::sin(2.0 * M_PI * f * t + h);
				}
				signal[position + i] += static_cast< float >(loudness * envelope * value * 0.3);
			}
			position += length + static_cast< std::size_t >((0.02 + 0.1 * uniform(random)) * RATE);
		}
		position += static_cast< std::size_t >((0.3 + 1.2 * uniform(random)) * RATE);
	}
	return signal;
}

/// Normalizes each stretch of transmitted audio to a common level, like the automatic gain control of a client
inline void normalize(Signal &signal) {
	float peak = 0;
	for (float value : signal) {
		peak = std::max(peak, std::fabs(value));
	}
	if (peak > 0) {
		for (float &value : signal) {
			value *= 0.5f / peak;
		}
	}
}

} // namespace SyntheticSpeech

#endif // MUMBLE_TESTS_SYNTHETICSPEECH_H_
