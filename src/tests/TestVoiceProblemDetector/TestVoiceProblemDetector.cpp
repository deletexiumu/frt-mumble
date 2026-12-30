// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "SyntheticSpeech.h"
#include "VoiceProblemDetector.h"

#include <QtTest>

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace {
using SyntheticSpeech::normalize;
using SyntheticSpeech::RATE;
using SyntheticSpeech::Signal;
using SyntheticSpeech::speech;

constexpr unsigned int FRAME = RATE / 100;

/// What a microphone next to speakers picks up: the sound later, quieter and with less treble
Signal echoOf(const Signal &source, double delaySeconds, float gain) {
	Signal echo(source.size(), 0.0f);
	const std::size_t delay = static_cast< std::size_t >(delaySeconds * RATE);
	float lowPass           = 0;
	for (std::size_t i = delay; i < source.size(); ++i) {
		lowPass += 0.3f * (source[i - delay] - lowPass);
		echo[i] = gain * lowPass;
	}
	return echo;
}

void add(Signal &target, const Signal &other) {
	for (std::size_t i = 0; i < target.size() && i < other.size(); ++i) {
		target[i] += other[i];
	}
}

struct Source {
	VoiceProblemDetector::SourceId id;
	Signal signal;
};

/// Feeds the sources frame by frame, leaving out the frames in which a source doesn't transmit
std::vector< VoiceProblemDetector::Problems > run(VoiceProblemDetector &detector, const std::vector< Source > &sources,
												  double seconds) {
	std::vector< VoiceProblemDetector::Problems > problems;

	const std::int64_t start = 1000000000LL;
	const std::size_t frames = static_cast< std::size_t >(seconds * 100);
	for (std::size_t frame = 0; frame < frames; ++frame) {
		const std::int64_t time = start + static_cast< std::int64_t >(frame) * VoiceProblemDetector::FRAME_US;
		for (const Source &source : sources) {
			const float *pcm = source.signal.data() + frame * FRAME;
			double energy    = 0;
			for (unsigned int i = 0; i < FRAME; ++i) {
				energy += static_cast< double >(pcm[i]) * pcm[i];
			}
			// Voice activity detection
			if (10.0 * std::log10(energy / FRAME + 1e-12) > -45.0) {
				detector.addAudio(source.id, time, pcm, FRAME, 1, RATE);
			}
		}
		if (frame % 50 == 49) {
			problems = detector.analyze(time + VoiceProblemDetector::FRAME_US);
		}
	}
	return problems;
}

std::vector< VoiceProblemDetector::Problems > run(const std::vector< Source > &sources, double seconds) {
	VoiceProblemDetector detector;
	return run(detector, sources, seconds);
}

/// Speech with the sound of bumping into the microphone every few seconds
Signal speechWithBursts(unsigned int seed, double seconds) {
	Signal signal = speech(seed, seconds);
	std::mt19937 random(seed + 1);
	std::uniform_real_distribution< float > noise(-1.0f, 1.0f);
	for (std::size_t start = 2 * RATE; start + RATE < signal.size(); start += 4 * RATE) {
		for (std::size_t i = 0; i < FRAME * 2; ++i) {
			const float decay = std::exp(-static_cast< float >(i) / (RATE * 0.004f));
			signal[start + i] += 0.95f * decay * noise(random);
		}
	}
	return signal;
}

const VoiceProblemDetector::Problems *find(const std::vector< VoiceProblemDetector::Problems > &problems,
										   VoiceProblemDetector::SourceId id) {
	for (const VoiceProblemDetector::Problems &entry : problems) {
		if (entry.source == id) {
			return &entry;
		}
	}
	return nullptr;
}
} // namespace

class TestVoiceProblemDetector : public QObject {
	Q_OBJECT
private slots:
	void echoOfOwnVoice();
	void echoOfSomeoneElse();
	void noEchoInConversation();
	void noEchoFromQuickAnswers();
	void loudBursts();
	void noBurstsInSpeech();
	void reset();
	void retainSources();
};

void TestVoiceProblemDetector::echoOfOwnVoice() {
	constexpr double seconds = 40;
	const Signal own         = speech(1, seconds);
	Signal other             = echoOf(own, 0.25, 0.3f);
	add(other, speech(2, seconds, 0.3));
	normalize(other);

	const auto problems = run({ { VoiceProblemDetector::OWN_AUDIO, own }, { 7, other } }, seconds);
	const VoiceProblemDetector::Problems *found = find(problems, 7);
	QVERIFY(found);
	QVERIFY(found->echo);
	QCOMPARE(found->echoOf, VoiceProblemDetector::OWN_AUDIO);
	QVERIFY(std::abs(found->echoDelayMs - 250) <= 30);
	QVERIFY(!find(problems, VoiceProblemDetector::OWN_AUDIO));
}

void TestVoiceProblemDetector::echoOfSomeoneElse() {
	constexpr double seconds = 40;
	const Signal speaker     = speech(3, seconds);
	Signal other             = echoOf(speaker, 0.15, 0.3f);
	add(other, speech(4, seconds, 0.3));
	normalize(other);

	const auto problems                         = run({ { 3, speaker }, { 4, other } }, seconds);
	const VoiceProblemDetector::Problems *found = find(problems, 4);
	QVERIFY(found);
	QVERIFY(found->echo);
	QCOMPARE(found->echoOf, 3u);
	QVERIFY(std::abs(found->echoDelayMs - 150) <= 30);
	QVERIFY(!find(problems, 3));
}

void TestVoiceProblemDetector::noEchoInConversation() {
	constexpr double seconds = 60;
	const auto problems      = run({ { VoiceProblemDetector::OWN_AUDIO, speech(5, seconds, 0.4) },
                                { 2, speech(6, seconds, 0.4) },
                                { 3, speech(7, seconds, 0.4) },
                                { 4, speech(8, seconds, 0.4) } },
                              seconds);
	QVERIFY(problems.empty());
}

void TestVoiceProblemDetector::noEchoFromQuickAnswers() {
	// Someone who answers each sentence right after it ends, always with the same gap
	constexpr double seconds = 60;
	const Signal phrases     = speech(9, 2.5);
	const Signal answers     = speech(10, 2.0);
	Signal own(static_cast< std::size_t >(seconds * RATE), 0.0f);
	Signal other(own.size(), 0.0f);
	for (std::size_t start = RATE; start + 5 * RATE < own.size(); start += 5 * RATE) {
		for (std::size_t i = 0; i < phrases.size(); ++i) {
			own[start + i] = phrases[i];
		}
		for (std::size_t i = 0; i < answers.size(); ++i) {
			other[start + phrases.size() + RATE / 4 + i] = answers[i];
		}
	}

	const auto problems = run({ { VoiceProblemDetector::OWN_AUDIO, own }, { 2, other } }, seconds);
	QVERIFY(problems.empty());
}

void TestVoiceProblemDetector::loudBursts() {
	constexpr double seconds = 60;

	const auto problems                         = run({ { 5, speechWithBursts(11, seconds) } }, seconds);
	const VoiceProblemDetector::Problems *found = find(problems, 5);
	QVERIFY(found);
	QVERIFY(found->harsh);
	QVERIFY(!found->echo);
}

void TestVoiceProblemDetector::noBurstsInSpeech() {
	constexpr double seconds = 60;
	QVERIFY(run({ { 5, speech(13, seconds) }, { 6, speech(14, seconds) } }, seconds).empty());
}

void TestVoiceProblemDetector::reset() {
	VoiceProblemDetector detector;
	const Signal signal = speech(15, 1);
	detector.addAudio(1, 0, signal.data(), static_cast< unsigned int >(signal.size()), 1, RATE);
	detector.reset();
	QVERIFY(detector.analyze(VoiceProblemDetector::FRAME_US * 100).empty());
}

void TestVoiceProblemDetector::retainSources() {
	constexpr double seconds = 60;
	VoiceProblemDetector detector;
	QVERIFY(find(run(detector, { { 5, speechWithBursts(11, seconds) } }, seconds), 5));

	const std::int64_t now = 1000000000LL + static_cast< std::int64_t >(seconds * 100) * VoiceProblemDetector::FRAME_US;
	detector.retainSources([](VoiceProblemDetector::SourceId id) { return id == 5; });
	QVERIFY(find(detector.analyze(now), 5));

	// Someone who left is forgotten, even while what was found about them would still be reported
	detector.retainSources([](VoiceProblemDetector::SourceId id) { return id != 5; });
	QVERIFY(detector.analyze(now).empty());
}

QTEST_APPLESS_MAIN(TestVoiceProblemDetector)
#include "TestVoiceProblemDetector.moc"
