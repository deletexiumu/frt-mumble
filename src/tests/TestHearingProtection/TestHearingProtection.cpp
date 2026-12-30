// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "HearingProtection.h"
#include "SyntheticSpeech.h"

#include <QtTest>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using HearingProtection::OutputLimiter;
using HearingProtection::SpikeGuard;
using SyntheticSpeech::RATE;
using SyntheticSpeech::Signal;

namespace {
constexpr unsigned int CHUNK = RATE / 100;

float toLinear(float db) {
	return std::pow(10.0f, db / 20.0f);
}

float peak(const Signal &signal, std::size_t begin, std::size_t end) {
	float result = 0;
	for (std::size_t i = begin; i < end; ++i) {
		result = std::max(result, std::fabs(signal[i]));
	}
	return result;
}

float rms(const Signal &signal, std::size_t begin, std::size_t end) {
	double sum = 0;
	for (std::size_t i = begin; i < end; ++i) {
		sum += static_cast< double >(signal[i]) * signal[i];
	}
	return static_cast< float >(std::sqrt(sum / static_cast< double >(end - begin)));
}

Signal normalizedSpeech(unsigned int seed, double seconds) {
	Signal signal = SyntheticSpeech::speech(seed, seconds);
	SyntheticSpeech::normalize(signal);
	return signal;
}

/// A knock on a microphone: a short burst of noise at full scale
void addKnock(Signal &signal, std::size_t start) {
	std::mt19937 random(7);
	std::uniform_real_distribution< float > noise(-1.0f, 1.0f);
	const std::size_t length = RATE / 20;
	for (std::size_t i = 0; i < length && start + i < signal.size(); ++i) {
		const float decay = std::exp(-static_cast< float >(i) / (0.01f * RATE));
		signal[start + i] = std::clamp(signal[start + i] + 2.0f * noise(random) * decay, -1.0f, 1.0f);
	}
	signal[start] = 1.0f;
}

/// Feeds the signal in chunks of 10 ms, as the mixer does, from @p begin to @p end
void guard(SpikeGuard &spikeGuard, Signal &signal, std::size_t begin, std::size_t end) {
	for (std::size_t i = begin; i < end; i += CHUNK) {
		spikeGuard.process(signal.data() + i, static_cast< unsigned int >(std::min< std::size_t >(CHUNK, end - i)), 1,
						   RATE);
	}
}
} // namespace

class TestHearingProtection : public QObject {
	Q_OBJECT
private slots:
	void knockIsPressedDownAtOnce();
	void knockOfUnknownSpeaker();
	void speechPassesAlmostUnchanged();
	void feedbackIsPressedDown();
	void stereoChannelsKeepTheirBalance();
	void outputStaysBelowTheLimit();
};

void TestHearingProtection::knockIsPressedDownAtOnce() {
	Signal signal           = normalizedSpeech(1, 20.0);
	const std::size_t knock = 15 * RATE;
	addKnock(signal, knock);

	SpikeGuard spikeGuard;
	guard(spikeGuard, signal, 0, knock);
	const float limit = toLinear(spikeGuard.usualPeakDb() + SpikeGuard::PEAK_MARGIN_DB);
	QVERIFY(limit < 0.5f);
	guard(spikeGuard, signal, knock, signal.size());

	// Already the first sample of the knock is pressed down, there is no delay
	QVERIFY(std::fabs(signal[knock]) <= limit * 1.001f);
	QVERIFY(peak(signal, knock, knock + RATE / 20) <= limit * 1.001f);
}

void TestHearingProtection::knockOfUnknownSpeaker() {
	Signal signal(RATE, 0.0f);
	addKnock(signal, RATE / 5);

	SpikeGuard spikeGuard;
	guard(spikeGuard, signal, 0, signal.size());

	QVERIFY(peak(signal, 0, signal.size())
			<= toLinear(SpikeGuard::INITIAL_PEAK_DB + SpikeGuard::PEAK_MARGIN_DB) * 1.001f);
}

void TestHearingProtection::speechPassesAlmostUnchanged() {
	const Signal original = normalizedSpeech(2, 30.0);
	Signal signal         = original;

	SpikeGuard spikeGuard;
	guard(spikeGuard, signal, 0, signal.size());

	// Once the guard knows the speaker, hardly any of their speech is made quieter by more than 1 dB
	std::size_t speaking = 0;
	std::size_t lowered  = 0;
	for (std::size_t i = 5 * RATE; i < signal.size(); ++i) {
		if (std::fabs(original[i]) > 0.01f) {
			++speaking;
			if (std::fabs(signal[i]) < std::fabs(original[i]) * toLinear(-1.0f)) {
				++lowered;
			}
		}
	}
	QVERIFY(speaking > 0);
	QVERIFY2(static_cast< double >(lowered) < 0.02 * static_cast< double >(speaking),
			 qPrintable(QString("%1 of %2 samples lowered").arg(lowered).arg(speaking)));
}

void TestHearingProtection::feedbackIsPressedDown() {
	Signal signal           = normalizedSpeech(3, 18.0);
	const std::size_t start = 15 * RATE;
	// A feedback tone at about the height of the speech peaks, but much louder
	for (std::size_t i = start; i < signal.size(); ++i) {
		signal[i] = 0.5f * static_cast< float >(std::sin(2.0 * M_PI * 1500.0 * static_cast< double >(i) / RATE));
	}
	const float before = rms(signal, start, signal.size());

	SpikeGuard spikeGuard;
	guard(spikeGuard, signal, 0, signal.size());

	QVERIFY(rms(signal, start + RATE / 5, signal.size()) < before * toLinear(-6.0f));
}

void TestHearingProtection::stereoChannelsKeepTheirBalance() {
	const Signal left = normalizedSpeech(4, 12.0);
	Signal stereo(left.size() * 2);
	for (std::size_t i = 0; i < left.size(); ++i) {
		stereo[2 * i]     = left[i];
		stereo[2 * i + 1] = 0.5f * left[i];
	}
	const std::size_t knock = 10 * RATE;
	stereo[2 * knock]       = 1.0f;
	stereo[2 * knock + 1]   = 0.5f;

	SpikeGuard spikeGuard;
	for (std::size_t frame = 0; frame < left.size(); frame += CHUNK) {
		spikeGuard.process(stereo.data() + 2 * frame, CHUNK, 2, RATE);
	}

	QVERIFY(stereo[2 * knock] < 0.5f);
	QCOMPARE(stereo[2 * knock + 1], 0.5f * stereo[2 * knock]);
}

void TestHearingProtection::outputStaysBelowTheLimit() {
	std::mt19937 random(5);
	std::uniform_real_distribution< float > noise(-1.0f, 1.0f);
	Signal quiet(RATE / 2);
	for (float &sample : quiet) {
		sample = 0.1f * noise(random);
	}
	Signal loud(RATE / 2);
	for (float &sample : loud) {
		sample = noise(random);
	}

	const float ceiling = toLinear(-12.0f);
	OutputLimiter limiter;
	Signal output = quiet;
	limiter.process(output.data(), static_cast< unsigned int >(output.size()), 1, RATE, ceiling);
	QVERIFY(output == quiet);

	output = loud;
	limiter.process(output.data(), static_cast< unsigned int >(output.size()), 1, RATE, ceiling);
	QVERIFY(peak(output, 0, output.size()) <= ceiling * 1.0001f);
}

QTEST_MAIN(TestHearingProtection)
#include "TestHearingProtection.moc"
