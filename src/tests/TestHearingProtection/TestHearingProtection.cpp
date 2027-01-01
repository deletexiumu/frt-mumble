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

/// A vowel of a low voice that gets louder and softer again, up to full scale, with harmonics below 4 kHz only
Signal loudVowels(double pitch) {
	Signal signal(2 * RATE, 0.0f);
	const std::size_t length = RATE / 4;
	for (std::size_t start = 0; start + length <= signal.size(); start += length + RATE / 20) {
		for (std::size_t i = 0; i < length; ++i) {
			const double t        = static_cast< double >(i) / RATE;
			const double envelope = std::sin(M_PI * static_cast< double >(i) / static_cast< double >(length));
			double value          = 0;
			for (int h = 1; pitch * h < 4000.0; ++h) {
				value += std::sin(2.0 * M_PI * pitch * h * t + h) / h;
			}
			signal[start + i] = static_cast< float >(envelope * value);
		}
	}
	const float top = peak(signal, 0, signal.size());
	for (float &sample : signal) {
		sample /= top;
	}
	return signal;
}

/// The share of the energy above 8 kHz in the loudest windows of 20 ms, in dB. The test signals have nothing there, so
/// it is what the processing added.
float distortionDb(const Signal &signal) {
	const std::size_t window = RATE / 50;
	float worst              = -200.0f;
	for (std::size_t start = 0; start + window <= signal.size(); start += window) {
		if (rms(signal, start, start + window) < 0.1f) {
			continue;
		}
		double total = 0;
		double high  = 0;
		for (std::size_t bin = 1; bin < window / 2; ++bin) {
			double re = 0;
			double im = 0;
			for (std::size_t i = 0; i < window; ++i) {
				const double hann  = 0.5 - 0.5 * std::cos(2.0 * M_PI * static_cast< double >(i) / window);
				const double value = hann * signal[start + i];
				const double angle = 2.0 * M_PI * static_cast< double >(bin * i) / window;
				re += value * std::cos(angle);
				im -= value * std::sin(angle);
			}
			const double energy = re * re + im * im;
			total += energy;
			if (bin * RATE / window >= 8000) {
				high += energy;
			}
		}
		worst = std::max(worst, static_cast< float >(10.0 * std::log10(high / total + 1e-20)));
	}
	return worst;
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
	void loudVoiceIsNotDistorted_data();
	void loudVoiceIsNotDistorted();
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

	// Already the first sample of the knock is pressed down
	const std::size_t played = knock + spikeGuard.delayFrames();
	QVERIFY(std::fabs(signal[played]) <= limit * 1.001f);
	QVERIFY(peak(signal, played, played + RATE / 20) <= limit * 1.001f);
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
	const std::size_t delay = spikeGuard.delayFrames();

	// Once the guard knows the speaker, hardly any of their speech is made quieter by more than 1 dB
	std::size_t speaking = 0;
	std::size_t lowered  = 0;
	for (std::size_t i = 5 * RATE; i + delay < signal.size(); ++i) {
		if (std::fabs(original[i]) > 0.01f) {
			++speaking;
			if (std::fabs(signal[i + delay]) < std::fabs(original[i]) * toLinear(-1.0f)) {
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

	const std::size_t played = knock + spikeGuard.delayFrames();
	QVERIFY(stereo[2 * played] < 0.5f);
	QCOMPARE(stereo[2 * played + 1], 0.5f * stereo[2 * played]);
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
	const std::size_t delay = limiter.delayFrames();
	QVERIFY(delay > 0);
	QVERIFY(std::equal(quiet.begin(), quiet.end() - static_cast< std::ptrdiff_t >(delay),
					   output.begin() + static_cast< std::ptrdiff_t >(delay)));

	output = loud;
	limiter.process(output.data(), static_cast< unsigned int >(output.size()), 1, RATE, ceiling);
	QVERIFY(peak(output, 0, output.size()) <= ceiling * 1.0001f);
}

void TestHearingProtection::loudVoiceIsNotDistorted_data() {
	QTest::addColumn< double >("pitch");
	QTest::addColumn< bool >("outputLimiter");

	for (double pitch : { 85.0, 120.0, 220.0 }) {
		QTest::addRow("output limiter, %d Hz", static_cast< int >(pitch)) << pitch << true;
		QTest::addRow("spike guard, %d Hz", static_cast< int >(pitch)) << pitch << false;
	}
}

void TestHearingProtection::loudVoiceIsNotDistorted() {
	QFETCH(double, pitch);
	QFETCH(bool, outputLimiter);

	// Voices arrive at up to full scale, because the automatic gain control of the senders aims that high. Pressing
	// them down must change the gain smoothly instead of following the waves, which sounds like a buzz.
	Signal signal = loudVowels(pitch);
	QVERIFY(distortionDb(signal) < -100.0f);

	const float ceiling = toLinear(-6.0f);
	if (outputLimiter) {
		OutputLimiter limiter;
		for (std::size_t i = 0; i < signal.size(); i += CHUNK) {
			limiter.process(signal.data() + i, CHUNK, 1, RATE, ceiling);
		}
		QVERIFY(peak(signal, 0, signal.size()) <= ceiling * 1.0001f);
	} else {
		SpikeGuard spikeGuard;
		guard(spikeGuard, signal, 0, signal.size());
		QVERIFY(peak(signal, 0, signal.size()) < 0.9f);
	}

	const float distortion = distortionDb(signal);
	QVERIFY2(distortion < -70.0f, qPrintable(QString("%1 dB above 8 kHz").arg(static_cast< double >(distortion))));
}

QTEST_MAIN(TestHearingProtection)
#include "TestHearingProtection.moc"
