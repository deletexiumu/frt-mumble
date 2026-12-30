// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_VOICEPROBLEMMONITOR_H_
#define MUMBLE_MUMBLE_VOICEPROBLEMMONITOR_H_

#include <QtCore/QObject>
#include <QtCore/QTimer>

class ClientUser;

/// Periodically asks Global::voiceProblemDetector which users have an echo or harsh audio, marks them and says so in
/// the log
class VoiceProblemMonitor : public QObject {
private:
	Q_OBJECT
	Q_DISABLE_COPY(VoiceProblemMonitor)

public:
	explicit VoiceProblemMonitor(QObject *parent = nullptr);

	/// @returns Whose voice the echo in the user's audio is, as HTML
	static QString echoSource(const ClientUser &user);

private:
	void update();
	void clear();
	static void announce(ClientUser &user, bool echo, bool harsh);

	QTimer m_timer;
	bool m_running = false;
};

#endif
