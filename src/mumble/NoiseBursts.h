// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_NOISEBURSTS_H_
#define MUMBLE_MUMBLE_NOISEBURSTS_H_

#include <array>
#include <chrono>
#include <cstddef>

/// Some speakers send a short buzz or crackle now and then, for example when their push-to-talk key bounces or
/// triggers by itself while the microphone picks up electrical noise. Such transmissions are far shorter than any word.
/// Once a speaker has sent several of them, their transmissions are held back until they are long enough to be speech,
/// and dropped if they end before.
namespace NoiseBursts {

using Clock = std::chrono::steady_clock;

/// Transmissions up to this long are taken for noise.
constexpr std::chrono::milliseconds SHORTEST_SPEECH(120);
/// How long a transmission of a filtered speaker is held back at most while it is still shorter than SHORTEST_SPEECH,
/// in case its end got lost.
constexpr std::chrono::milliseconds LONGEST_HOLD(300);

/// Follows the transmissions of one speaker.
class Tracker {
public:
	/// This many bursts within BURST_WINDOW start the filter.
	static constexpr std::size_t BURSTS_TO_FILTER = 3;
	static constexpr std::chrono::seconds BURST_WINDOW{ 30 };
	/// The filter stays on this long after the last burst.
	static constexpr std::chrono::minutes FILTER_TIME{ 10 };

	/// Tells that a transmission of @p length ended at @p end, including one that was dropped. @p complete tells
	/// whether its last packet arrived. Only transmissions that are complete and follow a complete one count, because a
	/// transmission cut by lost packets might go on in the next one.
	void addTransmission(std::chrono::milliseconds length, bool complete, Clock::time_point end);
	/// Whether short transmissions of the speaker are held back and dropped at @p now.
	bool isFiltering(Clock::time_point now) const;

private:
	std::array< Clock::time_point, BURSTS_TO_FILTER > m_bursts = {};
	std::size_t m_burstCount                                   = 0;
	bool m_afterIncomplete                                     = false;
	Clock::time_point m_filterUntil                            = {};
};

} // namespace NoiseBursts

#endif // MUMBLE_MUMBLE_NOISEBURSTS_H_
