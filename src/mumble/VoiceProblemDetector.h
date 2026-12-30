// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_VOICEPROBLEMDETECTOR_H_
#define MUMBLE_MUMBLE_VOICEPROBLEMDETECTOR_H_

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <vector>

/// Finds speakers whose audio contains an echo of someone else's voice, or that is harsh because of loud bursts and
/// clipping.
///
/// The audio threads feed what is played and what the local user transmits into addAudio(). An echo shows up as a
/// speaker's audio following the spectral envelope of another source with a constant delay. analyze() compares the
/// sources and returns what it found. All times are in microseconds of one monotonic clock.
class VoiceProblemDetector {
public:
	using SourceId = unsigned int;

	/// The source id of the audio the local user transmits
	static constexpr SourceId OWN_AUDIO = std::numeric_limits< SourceId >::max();

	static constexpr unsigned int BANDS       = 8;
	static constexpr std::int64_t FRAME_US    = 10000;
	static constexpr unsigned int RING_FRAMES = 512;
	static constexpr unsigned int WINDOW      = 200;
	static constexpr unsigned int MIN_LAG     = 3;
	/// The longest delay of an echo of the local user, who hears it after a round trip
	static constexpr unsigned int MAX_LAG = 120;
	/// The longest delay of an echo of someone else, which both the speaker and the local user hear at about the same
	/// time
	static constexpr unsigned int MAX_OTHER_LAG = 60;
	static constexpr float FLOOR_DB             = -80.0f;
	static constexpr float ACTIVE_DB            = -50.0f;
	static constexpr std::int64_t HOLD_US       = 180 * 1000000LL;
	static constexpr std::int64_t HARSH_SPAN_US = 60 * 1000000LL;

	struct Problems {
		SourceId source = 0;
		bool echo       = false;
		/// Whose voice is echoed
		SourceId echoOf = 0;
		int echoDelayMs = 0;
		/// Loud bursts or clipping
		bool harsh = false;

		bool operator==(const Problems &other) const {
			return source == other.source && echo == other.echo && echoOf == other.echoOf
				   && echoDelayMs == other.echoDelayMs && harsh == other.harsh;
		}
		bool operator!=(const Problems &other) const { return !(*this == other); }
	};

	/// @returns The current time of the clock addAudio() and analyze() expect
	static std::int64_t now();

	/// Adds a block of audio of the given source, starting at the given time. Interleaved channels are mixed down.
	/// Thread-safe.
	void addAudio(SourceId id, std::int64_t timeUs, const float *pcm, unsigned int frames, unsigned int channels,
				  unsigned int sampleRate);

	/// Forgets everything about the sources other than OWN_AUDIO that the given function doesn't keep. Thread-safe.
	void retainSources(const std::function< bool(SourceId id) > &keep);

	/// Forgets everything. Thread-safe.
	void reset();

	/// Compares the audio up to the given time. To be called from one thread only, a few times per second.
	///
	/// @returns The current problems of every source that has any
	std::vector< Problems > analyze(std::int64_t nowUs);

private:
	struct Frame {
		std::int64_t index = -1;
		std::array< float, BANDS > bands{};
		float level    = FLOOR_DB;
		bool saturated = false;
	};

	struct Biquad {
		float b0 = 0, b2 = 0, a1 = 0, a2 = 0;
		float z1 = 0, z2 = 0;

		float process(float x) {
			const float y = b0 * x + z1;
			z1            = -a1 * y + z2;
			z2            = b2 * x - a2 * y;
			return y;
		}
	};

	/// What the audio threads write
	struct Input {
		unsigned int sampleRate  = 0;
		unsigned int decimation  = 1;
		unsigned int frameLength = 0;
		std::array< Biquad, BANDS > filters;
		float decimationSum         = 0;
		unsigned int decimationFill = 0;
		std::array< double, BANDS > bandEnergy{};
		double energy             = 0;
		unsigned int saturation   = 0;
		unsigned int filled       = 0;
		std::int64_t nextIndex    = -1;
		std::vector< Frame > ring = std::vector< Frame >(RING_FRAMES);
	};

	struct EchoHit {
		std::int64_t timeUs;
		SourceId reference;
		int lag;
	};

	/// What analyze() keeps between calls
	struct Analysis {
		std::deque< EchoHit > echoHits;
		Problems problems;
		std::int64_t lastEchoHitUs = 0;
		std::size_t echoCount      = 0;
		std::deque< std::int64_t > harshEvents;
		std::int64_t lastHarshUs  = 0;
		std::int64_t scannedIndex = -1;
		std::array< float, 64 > levelHistogram{};
	};

	static void initFilters(Input &input, unsigned int sampleRate);
	static void finishFrame(Input &input);
	static const Frame *frameAt(const std::vector< Frame > &ring, std::int64_t index);

	static bool findEcho(const std::vector< Frame > &x, const std::vector< Frame > &r, std::int64_t end,
						 unsigned int maxLag, int &lag, float &score);
	static void scanHarsh(const std::vector< Frame > &frames, std::int64_t end, Analysis &analysis, std::int64_t nowUs);

	std::mutex m_mutex;
	std::unordered_map< SourceId, Input > m_inputs;
	std::unordered_map< SourceId, Analysis > m_analyses;
};

#endif
