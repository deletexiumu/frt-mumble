// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "VoiceProblemDetector.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace {
constexpr float BAND_CENTERS[VoiceProblemDetector::BANDS] = { 250, 400, 630, 1000, 1600, 2500, 4000, 6000 };
constexpr float BAND_Q                                    = 1.2f;
constexpr float SATURATION                                = 0.98f;
constexpr std::int64_t RESYNC_US                          = 30000;

constexpr unsigned int MIN_PRESENT_FRAMES = 80;
constexpr unsigned int MIN_ACTIVE_FRAMES  = 60;
constexpr unsigned int MIN_PAIRED_ACTIVE  = 30;
constexpr float MIN_CORRELATION           = 0.5f;
constexpr float MIN_PROMINENCE            = 0.25f;
constexpr int PROMINENCE_DISTANCE         = 10;
constexpr float MIN_SHARPNESS             = 0.15f;

constexpr std::int64_t ECHO_MEMORY_US = 30 * 1000000LL;
constexpr std::size_t MIN_ECHO_HITS   = 4;
constexpr std::int64_t MIN_ECHO_SPAN  = 2 * 1000000LL;
constexpr int LAG_TOLERANCE           = 3;

constexpr float HISTOGRAM_DECAY        = 0.9997f;
constexpr float MIN_HISTOGRAM_MASS     = 100.0f;
constexpr std::size_t MIN_HARSH_EVENTS = 6;
constexpr std::int64_t MIN_HARSH_SPAN  = 3 * 1000000LL;


float toDb(double meanSquare) {
	return static_cast< float >(10.0 * std::log10(meanSquare + 1e-12));
}

float histogramMedian(const std::array< float, 64 > &histogram, float &mass) {
	mass = 0;
	for (float count : histogram) {
		mass += count;
	}
	float seen = 0;
	for (std::size_t i = 0; i < histogram.size(); ++i) {
		seen += histogram[i];
		if (seen >= mass / 2) {
			return static_cast< float >(i) - 64.0f + 0.5f;
		}
	}
	return 0;
}
} // namespace

constexpr VoiceProblemDetector::SourceId VoiceProblemDetector::OWN_AUDIO;

std::int64_t VoiceProblemDetector::now() {
	return std::chrono::duration_cast< std::chrono::microseconds >(std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

void VoiceProblemDetector::initFilters(Input &input, unsigned int sampleRate) {
	input.sampleRate  = sampleRate;
	input.decimation  = std::max(1u, sampleRate / 16000);
	input.frameLength = sampleRate / 100;

	const float rate = static_cast< float >(sampleRate) / static_cast< float >(input.decimation);
	for (unsigned int b = 0; b < BANDS; ++b) {
		Biquad &filter = input.filters[b];
		filter         = Biquad();
		if (BAND_CENTERS[b] >= 0.45f * rate) {
			continue;
		}
		const float w0    = 2.0f * static_cast< float >(M_PI) * BAND_CENTERS[b] / rate;
		const float alpha = std::sin(w0) / (2.0f * BAND_Q);
		const float a0    = 1.0f + alpha;
		filter.b0         = alpha / a0;
		filter.b2         = -alpha / a0;
		filter.a1         = -2.0f * std::cos(w0) / a0;
		filter.a2         = (1.0f - alpha) / a0;
	}
}

void VoiceProblemDetector::finishFrame(Input &input) {
	Frame &frame = input.ring[static_cast< std::size_t >(input.nextIndex % RING_FRAMES)];
	frame.index  = input.nextIndex;
	frame.level  = toDb(input.energy / input.frameLength);

	const double decimated = static_cast< double >(input.frameLength) / input.decimation;
	for (unsigned int b = 0; b < BANDS; ++b) {
		frame.bands[b] = std::max(FLOOR_DB, toDb(input.bandEnergy[b] / decimated));
	}
	frame.saturated = input.saturation >= 3;

	++input.nextIndex;
	input.filled     = 0;
	input.energy     = 0;
	input.saturation = 0;
	input.bandEnergy.fill(0);
}

void VoiceProblemDetector::addAudio(SourceId id, std::int64_t timeUs, const float *pcm, unsigned int frames,
									unsigned int channels, unsigned int sampleRate) {
	if (!pcm || frames == 0 || channels == 0 || sampleRate < 8000) {
		return;
	}

	std::lock_guard< std::mutex > lock(m_mutex);

	Input &input = m_inputs[id];
	if (input.sampleRate != sampleRate) {
		initFilters(input, sampleRate);
		input.nextIndex = -1;
	}

	const std::int64_t expected =
		input.nextIndex * FRAME_US + static_cast< std::int64_t >(input.filled) * 1000000 / sampleRate;
	if (input.nextIndex < 0 || std::llabs(timeUs - expected) > RESYNC_US) {
		// A new talk spurt, or the clocks drifted apart
		input.nextIndex      = (timeUs + FRAME_US / 2) / FRAME_US;
		input.filled         = 0;
		input.energy         = 0;
		input.saturation     = 0;
		input.decimationSum  = 0;
		input.decimationFill = 0;
		input.bandEnergy.fill(0);
	}

	for (unsigned int i = 0; i < frames; ++i) {
		float sample = 0;
		for (unsigned int c = 0; c < channels; ++c) {
			const float value = pcm[i * channels + c];
			sample += value;
			if (std::fabs(value) >= SATURATION) {
				++input.saturation;
			}
		}
		sample /= static_cast< float >(channels);
		input.energy += static_cast< double >(sample) * sample;

		input.decimationSum += sample;
		if (++input.decimationFill == input.decimation) {
			const float decimated = input.decimationSum / static_cast< float >(input.decimation);
			for (unsigned int b = 0; b < BANDS; ++b) {
				const float filtered = input.filters[b].process(decimated);
				input.bandEnergy[b] += static_cast< double >(filtered) * filtered;
			}
			input.decimationSum  = 0;
			input.decimationFill = 0;
		}

		if (++input.filled == input.frameLength) {
			finishFrame(input);
		}
	}
}

void VoiceProblemDetector::retainSources(const std::function< bool(SourceId id) > &keep) {
	std::lock_guard< std::mutex > lock(m_mutex);
	for (auto it = m_inputs.begin(); it != m_inputs.end();) {
		it = (it->first == OWN_AUDIO || keep(it->first)) ? std::next(it) : m_inputs.erase(it);
	}
}

void VoiceProblemDetector::reset() {
	std::lock_guard< std::mutex > lock(m_mutex);
	m_inputs.clear();
}

const VoiceProblemDetector::Frame *VoiceProblemDetector::frameAt(const std::vector< Frame > &ring, std::int64_t index) {
	if (index < 0) {
		return nullptr;
	}
	const Frame &frame = ring[static_cast< std::size_t >(index % RING_FRAMES)];
	return frame.index == index ? &frame : nullptr;
}

bool VoiceProblemDetector::findEcho(const std::vector< Frame > &x, const std::vector< Frame > &r, std::int64_t end,
									unsigned int maxLag, int &lag, float &score) {
	std::vector< const Frame * > present;
	std::vector< std::int64_t > times;
	unsigned int active = 0;
	for (std::int64_t t = end - WINDOW; t < end; ++t) {
		if (const Frame *frame = frameAt(x, t)) {
			present.push_back(frame);
			times.push_back(t);
			active += frame->level > ACTIVE_DB;
		}
	}
	if (present.size() < MIN_PRESENT_FRAMES || active < MIN_ACTIVE_FRAMES) {
		return false;
	}

	unsigned int referenceActive = 0;
	for (std::int64_t t = end - WINDOW - maxLag; t <= end - MIN_LAG; ++t) {
		const Frame *frame = frameAt(r, t);
		referenceActive += frame && frame->level > ACTIVE_DB;
	}
	if (referenceActive < MIN_PAIRED_ACTIVE) {
		return false;
	}

	const std::size_t n = present.size();
	std::array< double, BANDS > mean{};
	for (const Frame *frame : present) {
		for (unsigned int b = 0; b < BANDS; ++b) {
			mean[b] += frame->bands[b];
		}
	}
	for (double &value : mean) {
		value /= static_cast< double >(n);
	}

	std::vector< float > centered(n * BANDS);
	double varianceX = 0;
	for (std::size_t i = 0; i < n; ++i) {
		for (unsigned int b = 0; b < BANDS; ++b) {
			const double value      = present[i]->bands[b] - mean[b];
			centered[i * BANDS + b] = static_cast< float >(value);
			varianceX += value * value;
		}
	}
	if (varianceX <= 0) {
		return false;
	}

	std::vector< float > correlation(maxLag + 1, 0.0f);
	std::vector< unsigned int > pairedActive(maxLag + 1, 0);
	for (unsigned int l = MIN_LAG; l <= maxLag; ++l) {
		std::array< double, BANDS > sum{}, sumSquares{};
		double covariance = 0;
		for (std::size_t i = 0; i < n; ++i) {
			const Frame *frame = frameAt(r, times[i] - l);
			if (frame && frame->level > ACTIVE_DB) {
				++pairedActive[l];
			}
			for (unsigned int b = 0; b < BANDS; ++b) {
				const double value = frame ? frame->bands[b] : FLOOR_DB;
				sum[b] += value;
				sumSquares[b] += value * value;
				covariance += centered[i * BANDS + b] * value;
			}
		}
		double varianceR = 0;
		for (unsigned int b = 0; b < BANDS; ++b) {
			varianceR += sumSquares[b] - sum[b] * sum[b] / static_cast< double >(n);
		}
		if (varianceR > 1e-6) {
			correlation[l] = static_cast< float >(covariance / std::sqrt(varianceX * varianceR));
		}
	}

	int best = -1;
	for (unsigned int l = MIN_LAG; l <= maxLag; ++l) {
		if (pairedActive[l] >= MIN_PAIRED_ACTIVE && pairedActive[l] * 4 >= n
			&& (best < 0 || correlation[l] > correlation[static_cast< std::size_t >(best)])) {
			best = static_cast< int >(l);
		}
	}
	if (best < 0) {
		return false;
	}

	double background  = 0;
	unsigned int count = 0;
	for (unsigned int l = MIN_LAG; l <= maxLag; ++l) {
		if (std::abs(static_cast< int >(l) - best) >= PROMINENCE_DISTANCE) {
			background += correlation[l];
			++count;
		}
	}
	background = count ? background / count : 0;

	const float peak = correlation[static_cast< std::size_t >(best)];
	lag              = best;
	score            = peak;
	// Speakers who take turns correlate too, but over a broad range of delays
	if (best - PROMINENCE_DISTANCE < static_cast< int >(MIN_LAG)
		|| best + PROMINENCE_DISTANCE > static_cast< int >(maxLag)) {
		return false;
	}
	const float sides = std::max(correlation[static_cast< std::size_t >(best - PROMINENCE_DISTANCE)],
								 correlation[static_cast< std::size_t >(best + PROMINENCE_DISTANCE)]);
	return peak >= MIN_CORRELATION && peak - static_cast< float >(background) >= MIN_PROMINENCE
		   && peak - sides >= MIN_SHARPNESS;
}

void VoiceProblemDetector::scanHarsh(const std::vector< Frame > &frames, std::int64_t end, Analysis &analysis,
									 std::int64_t nowUs) {
	const auto levelAt = [&frames](std::int64_t index) {
		const Frame *frame = frameAt(frames, index);
		return frame ? frame->level : FLOOR_DB;
	};

	const std::int64_t last = end - 6;
	std::int64_t i          = std::max(analysis.scannedIndex + 1, end - static_cast< std::int64_t >(RING_FRAMES) + 4);
	for (; i <= last; ++i) {
		const Frame *frame = frameAt(frames, i);
		if (!frame) {
			continue;
		}

		float mass         = 0;
		const float median = histogramMedian(analysis.levelHistogram, mass);
		if (frame->level > ACTIVE_DB) {
			for (float &count : analysis.levelHistogram) {
				count *= HISTOGRAM_DECAY;
			}
			const int bin = std::clamp(static_cast< int >(std::floor(frame->level)) + 64, 0, 63);
			analysis.levelHistogram[static_cast< std::size_t >(bin)] += 1.0f;
		}
		if (mass < MIN_HISTOGRAM_MASS) {
			continue;
		}

		const float peak   = std::max(frame->level, levelAt(i + 1));
		const float before = std::max({ levelAt(i - 1), levelAt(i - 2), levelAt(i - 3) });
		const float after  = std::min({ levelAt(i + 2), levelAt(i + 3), levelAt(i + 4) });
		const bool burst = peak >= -24.0f && peak >= before + 12.0f && after <= peak - 10.0f && peak >= median + 13.0f;
		const bool clipped = frame->saturated && frame->level >= median + 13.0f;
		if (burst || clipped) {
			analysis.harshEvents.push_back(nowUs - (end - i) * FRAME_US);
			i += 5;
		}
	}
	analysis.scannedIndex = std::max(analysis.scannedIndex, std::min(i - 1, last));

	while (!analysis.harshEvents.empty() && analysis.harshEvents.front() < nowUs - HARSH_SPAN_US) {
		analysis.harshEvents.pop_front();
	}
	if (analysis.harshEvents.size() >= MIN_HARSH_EVENTS
		&& analysis.harshEvents.back() - analysis.harshEvents.front() >= MIN_HARSH_SPAN) {
		analysis.problems.harsh = true;
		analysis.lastHarshUs    = nowUs;
	} else if (analysis.problems.harsh && nowUs - analysis.lastHarshUs > HOLD_US) {
		analysis.problems.harsh = false;
	}
}

std::vector< VoiceProblemDetector::Problems > VoiceProblemDetector::analyze(std::int64_t nowUs) {
	std::unordered_map< SourceId, std::vector< Frame > > snapshot;
	{
		std::lock_guard< std::mutex > lock(m_mutex);
		for (const auto &entry : m_inputs) {
			snapshot.emplace(entry.first, entry.second.ring);
		}
	}

	for (auto it = m_analyses.begin(); it != m_analyses.end();) {
		it = snapshot.count(it->first) ? std::next(it) : m_analyses.erase(it);
	}

	const std::int64_t end = nowUs / FRAME_US;
	std::vector< Problems > result;
	for (const auto &entry : snapshot) {
		const SourceId id = entry.first;
		if (id == OWN_AUDIO) {
			continue;
		}

		Analysis &analysis       = m_analyses[id];
		analysis.problems.source = id;
		scanHarsh(entry.second, end, analysis, nowUs);

		SourceId bestReference = 0;
		int bestLag            = 0;
		float bestScore        = 0;
		bool found             = false;
		for (const auto &reference : snapshot) {
			int lag                   = 0;
			float score               = 0;
			const unsigned int maxLag = reference.first == OWN_AUDIO ? MAX_LAG : MAX_OTHER_LAG;
			if (reference.first != id && findEcho(entry.second, reference.second, end, maxLag, lag, score)
				&& (!found || score > bestScore)) {
				found         = true;
				bestReference = reference.first;
				bestLag       = lag;
				bestScore     = score;
			}
		}
		if (found) {
			analysis.echoHits.push_back({ nowUs, bestReference, bestLag });
		}
		while (!analysis.echoHits.empty() && analysis.echoHits.front().timeUs < nowUs - ECHO_MEMORY_US) {
			analysis.echoHits.pop_front();
		}

		// The echo of a reference has to show up again and again with about the same delay
		std::size_t bestCount = 0;
		for (const EchoHit &candidate : analysis.echoHits) {
			std::size_t count  = 0;
			std::int64_t first = nowUs, lastHit = 0;
			for (const EchoHit &hit : analysis.echoHits) {
				if (hit.reference == candidate.reference && std::abs(hit.lag - candidate.lag) <= LAG_TOLERANCE) {
					++count;
					first   = std::min(first, hit.timeUs);
					lastHit = std::max(lastHit, hit.timeUs);
				}
			}
			if (count >= MIN_ECHO_HITS && lastHit - first >= MIN_ECHO_SPAN && count > bestCount) {
				bestCount                     = count;
				analysis.problems.echo        = true;
				analysis.problems.echoOf      = candidate.reference;
				analysis.problems.echoDelayMs = candidate.lag * static_cast< int >(FRAME_US / 1000);
				analysis.lastEchoHitUs        = lastHit;
			}
		}
		if (analysis.problems.echo && nowUs - analysis.lastEchoHitUs > HOLD_US) {
			analysis.problems.echo = false;
		}

		if (bestCount > 0) {
			analysis.echoCount = bestCount;
		}
	}

	for (const auto &entry : m_analyses) {
		Problems problems = entry.second.problems;
		// Audio that contains an echo of another source also looks a bit like the reverse
		const auto other = m_analyses.find(problems.echoOf);
		if (problems.echo && other != m_analyses.end() && other->second.problems.echo
			&& other->second.problems.echoOf == entry.first && other->second.echoCount > entry.second.echoCount) {
			problems.echo = false;
		}
		if (problems.echo || problems.harsh) {
			result.push_back(problems);
		}
	}

	return result;
}
