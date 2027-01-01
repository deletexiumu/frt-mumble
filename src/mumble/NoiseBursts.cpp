// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "NoiseBursts.h"

#include <algorithm>

namespace NoiseBursts {

void Tracker::addTransmission(std::chrono::milliseconds length, bool complete, Clock::time_point end) {
	const bool afterIncomplete = m_afterIncomplete;
	m_afterIncomplete          = !complete;
	if (!complete || afterIncomplete || length <= std::chrono::milliseconds::zero() || length > SHORTEST_SPEECH) {
		return;
	}

	// Keeps the last BURSTS_TO_FILTER bursts, oldest first
	if (m_burstCount == m_bursts.size()) {
		std::rotate(m_bursts.begin(), m_bursts.begin() + 1, m_bursts.end());
		--m_burstCount;
	}
	m_bursts[m_burstCount++] = end;

	if (isFiltering(end) || (m_burstCount == m_bursts.size() && end - m_bursts.front() <= BURST_WINDOW)) {
		m_filterUntil = end + FILTER_TIME;
	}
}

bool Tracker::isFiltering(Clock::time_point now) const {
	return now < m_filterUntil;
}

} // namespace NoiseBursts
