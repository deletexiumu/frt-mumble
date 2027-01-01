// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "NoiseBursts.h"

#include <QtTest>

using namespace std::chrono_literals;
using NoiseBursts::Clock;
using NoiseBursts::Tracker;

namespace {
const Clock::time_point START = Clock::time_point() + 1h;
} // namespace

class TestNoiseBursts : public QObject {
	Q_OBJECT
private slots:
	void speechIsNotFiltered();
	void repeatedBurstsStartTheFilter();
	void scatteredBurstsDontStartTheFilter();
	void filterEndsAfterQuietTime();
	void furtherBurstsKeepTheFilterOn();
	void burstsOfTheShortestLengthCount();
	void cutTransmissionsDontCount();
};

void TestNoiseBursts::speechIsNotFiltered() {
	Tracker tracker;
	for (int i = 0; i < 20; ++i) {
		tracker.addTransmission(NoiseBursts::SHORTEST_SPEECH + 50ms, true, START + i * 2s);
	}
	QVERIFY(!tracker.isFiltering(START + 40s));
}

void TestNoiseBursts::repeatedBurstsStartTheFilter() {
	// Like a microphone that sent three buzzes of about 70 ms within seven seconds
	Tracker tracker;
	tracker.addTransmission(70ms, true, START);
	tracker.addTransmission(70ms, true, START + 5s);
	QVERIFY(!tracker.isFiltering(START + 5s));
	tracker.addTransmission(60ms, true, START + 7s);
	QVERIFY(tracker.isFiltering(START + 7s));
	QVERIFY(tracker.isFiltering(START + 7s + Tracker::FILTER_TIME - 1s));
}

void TestNoiseBursts::scatteredBurstsDontStartTheFilter() {
	// A single short word now and then, like "ok"
	Tracker tracker;
	for (int i = 0; i < 10; ++i) {
		tracker.addTransmission(100ms, true, START + i * 20s);
		QVERIFY(!tracker.isFiltering(START + i * 20s));
	}
}

void TestNoiseBursts::filterEndsAfterQuietTime() {
	Tracker tracker;
	for (int i = 0; i < 3; ++i) {
		tracker.addTransmission(70ms, true, START + i * 1s);
	}
	QVERIFY(tracker.isFiltering(START + 2s));
	// Speech doesn't end the filter early, only time does
	tracker.addTransmission(2s, true, START + 1min);
	QVERIFY(tracker.isFiltering(START + 1min));
	QVERIFY(!tracker.isFiltering(START + 2s + Tracker::FILTER_TIME));
}

void TestNoiseBursts::furtherBurstsKeepTheFilterOn() {
	Tracker tracker;
	for (int i = 0; i < 3; ++i) {
		tracker.addTransmission(70ms, true, START + i * 1s);
	}
	// A dropped burst counts as well
	tracker.addTransmission(70ms, true, START + 8min);
	QVERIFY(tracker.isFiltering(START + 8min + Tracker::FILTER_TIME - 1s));
}

void TestNoiseBursts::burstsOfTheShortestLengthCount() {
	// With packets of 60 ms, a buzz of 70 ms is sent as 120 ms
	Tracker tracker;
	for (int i = 0; i < 3; ++i) {
		tracker.addTransmission(NoiseBursts::SHORTEST_SPEECH, true, START + i * 1s);
	}
	QVERIFY(tracker.isFiltering(START + 2s));
}

void TestNoiseBursts::cutTransmissionsDontCount() {
	// On a bad network, a transmission whose packets stopped coming ends without its last packet, and the rest of it
	// arrives as a new one
	Tracker tracker;
	for (int i = 0; i < 5; ++i) {
		tracker.addTransmission(80ms, false, START + i * 2s);
		tracker.addTransmission(40ms, true, START + i * 2s + 300ms);
	}
	QVERIFY(!tracker.isFiltering(START + 10s));
}

QTEST_MAIN(TestNoiseBursts)
#include "TestNoiseBursts.moc"
