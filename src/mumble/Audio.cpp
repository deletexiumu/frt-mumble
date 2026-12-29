// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Audio.h"

#include "AudioInput.h"
#include "AudioOutput.h"
#include "Log.h"
#include "PacketDataStream.h"
#include "PluginManager.h"
#ifdef USE_LIVE_TRANSLATE
#	include "livetranslate/Service.h"
#endif
#include "Global.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <algorithm>
#include <atomic>
#include <cstring>


#define DOUBLE_RAND (rand() / static_cast< double >(RAND_MAX))

using namespace mumble;

LoopUser LoopUser::lpLoopy;

LoopUser::LoopUser() {
	qsName    = QLatin1String("Loopy");
	uiSession = 0;
	iId       = 0;
	bMute = bDeaf = bSuppress = false;
	bLocalIgnore = bLocalMute = bSelfDeaf = false;
	tsState                               = Settings::Passive;
	cChannel                              = nullptr;
	qetTicker.start();
	qetLastFetch.start();
}

void LoopUser::addFrame(const Protocol::AudioData &audioData) {
	if (DOUBLE_RAND < Global::get().s.dPacketLoss) {
		qWarning("Drop");
		return;
	}

	{
		QMutexLocker l(&qmLock);
		bool restart = (qetLastFetch.elapsed() > 100);

		qint64 time = qetTicker.elapsed();

		float r;
		if (restart)
			r = 0;
		else
			r = static_cast< float >(DOUBLE_RAND * Global::get().s.dMaxPacketDelay);


		float virtualArrivalTime = static_cast< float >(time) + r;
		// Insert default-constructed AudioPacket object and only then fill its data in-place. This is necessary to
		// avoid any moving around of the payload vector which would mess up our pointers in the AudioData object.
		m_packets[virtualArrivalTime] = AudioPacket{};
		AudioPacket &packet           = m_packets[virtualArrivalTime];

		// copy audio data to packet
		packet.payload.resize(audioData.payload.size());
		std::memcpy(packet.payload.data(), audioData.payload.data(), audioData.payload.size());

		packet.audioData = audioData;
		// The audio data is now stored in the payload vector and thus this is where we should point the used view (we
		// don't own the original buffer and can thus not guarantee what happens with it once this function returns).
		packet.audioData.payload = { packet.payload.data(), packet.payload.size() };
	}

	// Restart check
	if (qetLastFetch.elapsed() > 100) {
		AudioOutputPtr ao = Global::get().ao;
		if (ao) {
			Protocol::AudioData empty;
			empty.usedCodec = audioData.usedCodec;
			ao->addFrameToBuffer(this, empty);
		}
	}
}

void LoopUser::fetchFrames() {
	QMutexLocker l(&qmLock);

	AudioOutputPtr ao(Global::get().ao);
	if (!ao || m_packets.empty()) {
		return;
	}

	float cmp = static_cast< float >(qetTicker.elapsed());

	auto it = m_packets.begin();
	while (it != m_packets.end()) {
		if (it->first > cmp) {
			break;
		}

		ao->addFrameToBuffer(this, it->second.audioData);

		it = m_packets.erase(it);
	}

	qetLastFetch.restart();
}

RecordUser::RecordUser() {
	qsName = QLatin1String("Recorder");
}

RecordUser::~RecordUser() {
	AudioOutputPtr ao = Global::get().ao;
	if (ao)
		ao->removeUser(this);
}

void RecordUser::addFrame(const Protocol::AudioData &audioData) {
	AudioOutputPtr ao(Global::get().ao);
	if (!ao)
		return;

	ao->addFrameToBuffer(this, audioData);
}

namespace {
void connectInput(const AudioInputPtr &ai) {
	if (!ai) {
		return;
	}

	// The plugins might want to change the audio before it gets further processed, so the connection has to be direct
	QObject::connect(ai.get(), &AudioInput::audioInputEncountered, Global::get().pluginManager,
					 &PluginManager::on_audioInput, Qt::DirectConnection);
}

void connectOutput(const AudioOutputPtr &ao) {
	if (!ao) {
		return;
	}

	// The plugins might want to change the audio before it gets further processed, so the connections have to be
	// direct
	QObject::connect(ao.get(), &AudioOutput::audioSourceFetched, Global::get().pluginManager,
					 &PluginManager::on_audioSourceFetched, Qt::DirectConnection);
	QObject::connect(ao.get(), &AudioOutput::audioOutputAboutToPlay, Global::get().pluginManager,
					 &PluginManager::on_audioOutputAboutToPlay, Qt::DirectConnection);

#ifdef USE_LIVE_TRANSLATE
	// The buffers of the sources use the frequency of the mixer regardless of the reported one
	const AudioOutput *output = ao.get();
	QObject::connect(
		output, &AudioOutput::audioSourceFetched, Global::get().liveTranslate,
		[output](const float *pcm, unsigned int frames, unsigned int channels, unsigned int, bool,
				 const ClientUser *user) {
			if (user) {
				Global::get().liveTranslate->addAudio(user->uiSession, output->getMixerFreq(), pcm, frames, channels);
			}
		},
		Qt::DirectConnection);
#endif
}
} // namespace

void Audio::startOutput(const QString &output) {
	Global::get().ao = AudioOutputRegistrar::newFromChoice(output);
	connectOutput(Global::get().ao);
	if (Global::get().ao)
		Global::get().ao->start(QThread::HighPriority);
}

void Audio::stopOutput() {
	// Take a copy of the global AudioOutput shared pointer
	// to keep a reference around.
	AudioOutputPtr ao = Global::get().ao;

	// Reset the global AudioOutput shared pointer to the null pointer.
	Global::get().ao.reset();

	// Wait until our copy of the AudioOutput shared pointer (ao)
	// is the only one left.
	while (ao.get() && ao.use_count() > 1) {
		QThread::yieldCurrentThread();
	}

	// Reset our copy of the AudioOutput shared pointer.
	// This causes the AudioOutput destructor to be called
	// right here in this function, on the main thread.
	// Our audio backends expect this to happen.
	ao.reset();
}

void Audio::startInput(const QString &input) {
	Global::get().ai = AudioInputRegistrar::newFromChoice(input);
	connectInput(Global::get().ai);
	if (Global::get().ai)
		Global::get().ai->start(QThread::HighestPriority);
}

void Audio::stopInput() {
	// Take a copy of the global AudioInput shared pointer
	// to keep a reference around.
	AudioInputPtr ai = Global::get().ai;

	// Reset the global AudioInput shared pointer to the null pointer.
	Global::get().ai.reset();

	// Wait until our copy of the AudioInput shared pointer (ai)
	// is the only one left.
	while (ai.get() && ai.use_count() > 1) {
		QThread::yieldCurrentThread();
	}

	// Reset our copy of the AudioInput shared pointer.
	// This causes the AudioInput destructor to be called
	// right here in this function, on the main thread.
	// Our audio backends expect this to happen.
	ai.reset();
}

void Audio::start(const QString &input, const QString &output) {
	startInput(input);
	startOutput(output);
}

namespace {
std::atomic< int > pendingRestart{ 0 };

void restartNow() {
	const int what = pendingRestart.exchange(0);

	// Only restart what is supposed to be running. While the audio is stopped on purpose (e.g. while the settings are
	// applied), whoever stopped it will start it again.
	const bool input  = (what & Audio::RestartInput) && Global::get().ai;
	const bool output = (what & Audio::RestartOutput) && Global::get().ao;

	if (input && output) {
		qWarning("Audio: Restarting the audio input and output");
		Audio::stop();
		Audio::start();
	} else if (input) {
		qWarning("Audio: Restarting the audio input");
		Audio::stopInput();
		Audio::startInput();
	} else if (output) {
		qWarning("Audio: Restarting the audio output");
		Audio::stopOutput();
		Audio::startOutput();
	}
}
} // namespace

void Audio::scheduleRestart(int what, int delayMs) {
	if (pendingRestart.fetch_or(what) != 0) {
		// A restart is already on its way and will take care of this request as well
		return;
	}

	QCoreApplication *app = QCoreApplication::instance();
	if (!app) {
		pendingRestart = 0;
		return;
	}

	QMetaObject::invokeMethod(
		app, [delayMs]() { QTimer::singleShot(delayMs, QCoreApplication::instance(), restartNow); },
		Qt::QueuedConnection);
}

void Audio::recoverFromFailure(int what) {
	// Index 0 is the input, index 1 the output
	static std::atomic< int > failures[2];
	static std::atomic< qint64 > lastFailure[2];

	static const QElapsedTimer clock = []() {
		QElapsedTimer timer;
		timer.start();
		return timer;
	}();

	constexpr int MAX_DELAY_MS = 30000;
	// After this long without a failure, a new failure is treated as the first one again
	constexpr qint64 FORGET_AFTER_MS = 60000;

	int delayMs = 0;
	for (int i = 0; i < 2; ++i) {
		if (!(what & (i == 0 ? RestartInput : RestartOutput))) {
			continue;
		}

		const qint64 now = clock.elapsed();
		if (now - lastFailure[i].exchange(now) > FORGET_AFTER_MS) {
			failures[i] = 0;
		}

		// 1 s, 2 s, 4 s, ... up to 30 s
		const int count = std::min(failures[i]++, 5);
		delayMs         = std::max(delayMs, std::min(1000 << count, MAX_DELAY_MS));
	}

	if (delayMs > 0) {
		qWarning("Audio: The audio %s stopped unexpectedly, trying to restart it in %d ms",
				 what == RestartBoth ? "input and output" : (what & RestartInput ? "input" : "output"), delayMs);
		scheduleRestart(what, delayMs);
	}
}

void Audio::stop() {
	// Take copies of the global AudioInput and AudioOutput
	// shared pointers to keep a reference to each of them
	// around.
	AudioInputPtr ai  = Global::get().ai;
	AudioOutputPtr ao = Global::get().ao;

	// Reset the global AudioInput and AudioOutput shared pointers
	// to the null pointer.
	Global::get().ao.reset();
	Global::get().ai.reset();

	// Wait until our copies of the AudioInput and AudioOutput shared pointers
	// (ai and ao) are the only ones left.
	while ((ai.get() && ai.use_count() > 1) || (ao.get() && ao.use_count() > 1)) {
		QThread::yieldCurrentThread();
	}

	// Reset our copies of the AudioInput and AudioOutput
	// shared pointers.
	// This causes the AudioInput and AudioOutput destructors
	// to be called right here in this function, on the main
	// thread. Our audio backends expect this to happen.
	//
	// One such example is PulseAudioInput, whose destructor
	// takes the PulseAudio mainloop lock. If the destructor
	// is called inside one of the PulseAudio callbacks that
	// take copies of Global::get().ai, the destructor will try to also
	// take the mainloop lock, causing an abort().
	ai.reset();
	ao.reset();
}

#undef DOUBLE_RAND
