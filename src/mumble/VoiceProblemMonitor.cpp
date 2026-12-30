// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "VoiceProblemMonitor.h"

#include "ClientUser.h"
#include "Log.h"
#include "VoiceProblemDetector.h"
#include "Global.h"

#include <QtCore/QHash>
#include <QtCore/QList>

VoiceProblemMonitor::VoiceProblemMonitor(QObject *parent) : QObject(parent) {
	m_timer.setInterval(500);
	connect(&m_timer, &QTimer::timeout, this, &VoiceProblemMonitor::update);
	m_timer.start();
}

void VoiceProblemMonitor::clear() {
	Global::get().voiceProblemDetector.reset();

	QReadLocker lock(&ClientUser::c_qrwlUsers);
	for (ClientUser *user : ClientUser::c_qmUsers) {
		VoiceProblemDetector::Problems none;
		none.source = user->uiSession;
		user->setVoiceProblems(none);
	}
}

void VoiceProblemMonitor::update() {
	VoiceProblemDetector &detector = Global::get().voiceProblemDetector;

	if (!Global::get().s.detectVoiceProblems || Global::get().uiSession == 0) {
		if (m_running) {
			clear();
			m_running = false;
		}
		return;
	}
	m_running = true;

	{
		// Otherwise the audio of everyone who ever talked would be analyzed until the connection ends, and a user who
		// gets the session of someone who left would inherit what was found about them
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		detector.retainSources([](VoiceProblemDetector::SourceId id) { return ClientUser::c_qmUsers.contains(id); });
	}

	QHash< unsigned int, VoiceProblemDetector::Problems > found;
	for (const VoiceProblemDetector::Problems &problems : detector.analyze(VoiceProblemDetector::now())) {
		found.insert(problems.source, problems);
	}

	QList< QPair< ClientUser *, VoiceProblemDetector::Problems > > changed;
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		for (ClientUser *user : ClientUser::c_qmUsers) {
			VoiceProblemDetector::Problems problems = found.value(user->uiSession);
			problems.source                         = user->uiSession;
			if (problems != user->voiceProblems) {
				changed.append({ user, problems });
			}
		}
	}

	for (const auto &change : changed) {
		ClientUser &user                           = *change.first;
		const VoiceProblemDetector::Problems &next = change.second;
		const bool newEcho                         = next.echo && !user.voiceProblems.echo;
		const bool newHarsh                        = next.harsh && !user.voiceProblems.harsh;
		user.setVoiceProblems(next);
		announce(user, newEcho, newHarsh);
	}
}

QString VoiceProblemMonitor::echoSource(const ClientUser &user) {
	if (user.voiceProblems.echoOf == VoiceProblemDetector::OWN_AUDIO) {
		return tr("your voice");
	}
	if (const ClientUser *other = ClientUser::get(user.voiceProblems.echoOf)) {
		return tr("the voice of %1").arg(other->qsName);
	}
	return tr("someone else's voice");
}

void VoiceProblemMonitor::announce(ClientUser &user, bool echo, bool harsh) {
	const QString name = Log::formatClientUser(&user, Log::Target);
	if (echo) {
		Global::get().l->log(Log::Information, tr("%1 has an echo: %2 comes back in their audio. You can mute them for "
												  "a while from their context menu.")
												   .arg(name, echoSource(user).toHtmlEscaped()));
	}
	if (harsh) {
		Global::get().l->log(Log::Information, tr("The audio of %1 has loud bursts or clipping. You can mute them for "
												  "a while from their context menu.")
												   .arg(name));
	}
}
