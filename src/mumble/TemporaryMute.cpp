// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "TemporaryMute.h"

#include "ClientUser.h"
#include "Database.h"
#include "Log.h"
#include "Global.h"

#include <QtCore/QLocale>

void TemporaryMute::start(ClientUser &user, const QDateTime &end) {
	user.temporaryMuteEnd = end;
	if (user.bLocalMute) {
		emit user.muteDeafStateChanged();
	} else {
		user.setLocalMute(true);
	}

	if (!user.qsHash.isEmpty()) {
		// The mute is supposed to end, even if it was there before
		Global::get().db->setLocalMuted(user.qsHash, false);
		Global::get().db->setTemporaryMuteEnd(user.qsHash, end);
	}

	Global::get().l->log(Log::Information, tr("You muted %1 until %2.")
											   .arg(Log::formatClientUser(&user, Log::Target))
											   .arg(formatEnd(end).toHtmlEscaped()));
}

void TemporaryMute::stop(ClientUser &user, bool expired) {
	if (!user.temporaryMuteEnd.isValid()) {
		return;
	}

	user.temporaryMuteEnd = QDateTime();
	if (user.bLocalMute) {
		user.setLocalMute(false);
	} else {
		emit user.muteDeafStateChanged();
	}

	if (!user.qsHash.isEmpty()) {
		Global::get().db->setTemporaryMuteEnd(user.qsHash, QDateTime());
	}

	if (expired) {
		Global::get().l->log(
			Log::Information,
			tr("%1 is no longer muted, the time you set is over.").arg(Log::formatClientUser(&user, Log::Target)));
	}
}

void TemporaryMute::restore(ClientUser &user) {
	if (user.qsHash.isEmpty()) {
		return;
	}

	const QDateTime end = Global::get().db->getTemporaryMuteEnd(user.qsHash);
	if (end.isValid()) {
		user.temporaryMuteEnd = end;
		user.setLocalMute(true);
	}
}

void TemporaryMute::expire() {
	const QDateTime now = QDateTime::currentDateTimeUtc();

	QList< ClientUser * > expired;
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		for (ClientUser *user : ClientUser::c_qmUsers) {
			if (user->temporaryMuteEnd.isValid() && user->temporaryMuteEnd <= now) {
				expired << user;
			}
		}
	}

	for (ClientUser *user : expired) {
		stop(*user, true);
	}
}

QString TemporaryMute::formatEnd(const QDateTime &end) {
	const QDateTime local = end.toLocalTime();
	const QLocale locale;
	if (local.date() == QDate::currentDate()) {
		return locale.toString(local.time(), QLocale::ShortFormat);
	}
	return locale.toString(local, QLocale::ShortFormat);
}
