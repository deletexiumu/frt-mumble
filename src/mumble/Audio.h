// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_AUDIO_H_
#define MUMBLE_MUMBLE_AUDIO_H_

#include <QtCore/QByteArray>
#include <QtCore/QElapsedTimer>
#include <QtCore/QMultiMap>
#include <QtCore/QMutex>
#include <QtCore/QString>
#include <QtCore/QVariant>

#include "ClientUser.h"
#include "MumbleProtocol.h"

#include <unordered_map>
#include <vector>

#define SAMPLE_RATE 48000

// interaural delay (in samples) for a sound coming directly from the side of the head
// A Wikipedia article claims the average distance between ears is 15.2 cm for men
// (0.44 ms) and 14.4 cm for women (0.42 ms). We decided to set the delay to 0.43 ms.
// The delay is calculated from the distance and the speed of sound.
constexpr unsigned int INTERAURAL_DELAY =
	static_cast< unsigned int >(0.00043f / (1 / static_cast< float >(SAMPLE_RATE)));

typedef QPair< QString, QVariant > audioDevice;

class LoopUser : public ClientUser {
private:
	Q_DISABLE_COPY(LoopUser)
protected:
	struct AudioPacket {
		std::vector< mumble::Protocol::byte > payload;
		mumble::Protocol::AudioData audioData;
	};
	QMutex qmLock;
	QElapsedTimer qetTicker;
	QElapsedTimer qetLastFetch;
	std::unordered_map< float, AudioPacket > m_packets;
	LoopUser();

public:
	static LoopUser lpLoopy;
	void addFrame(const mumble::Protocol::AudioData &audioData);
	void fetchFrames();
};

class RecordUser : public ClientUser {
private:
	Q_OBJECT
	Q_DISABLE_COPY(RecordUser)
public:
	RecordUser();
	~RecordUser() Q_DECL_OVERRIDE;
	void addFrame(const mumble::Protocol::AudioData &audioData);
};

namespace Audio {
void startInput(const QString &input = QString());
void stopInput();

void startOutput(const QString &output = QString());
void stopOutput();

void start(const QString &input = QString(), const QString &output = QString());
void stop();

enum RestartFlag : int { RestartInput = 1, RestartOutput = 2, RestartBoth = RestartInput | RestartOutput };

/// Restarts the audio input and/or output on the main thread, shortly after the call. May be called from any thread,
/// including the callbacks of the audio backends. Requests that arrive before the restart happens are merged, so
/// that a burst of device notifications leads to a single restart.
///
/// The audio backends must not restart themselves from within their own threads or callbacks: that would destroy
/// the object that is running the code and swap the global audio pointers while other threads read them.
void scheduleRestart(int what, int delayMs = 300);

/// Asks for a restart after the stream of a backend died while it was supposed to run, e.g. because the device
/// vanished. Repeated failures are retried with increasing delays, so that a device that keeps failing doesn't cause
/// a restart loop.
void recoverFromFailure(int what);
} // namespace Audio

#endif
