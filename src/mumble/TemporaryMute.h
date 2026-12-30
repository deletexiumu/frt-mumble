// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_TEMPORARYMUTE_H_
#define MUMBLE_MUMBLE_TEMPORARYMUTE_H_

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QString>

class ClientUser;

/// Local mutes that end by themselves. They are kept in the database by certificate hash, so they last across
/// reconnects and restarts.
class TemporaryMute {
	Q_DECLARE_TR_FUNCTIONS(TemporaryMute)

public:
	/// Mutes the user locally until the given time
	static void start(ClientUser &user, const QDateTime &end);
	/// Unmutes the user, if they are muted for a while
	///
	/// @param expired Whether the time set for the mute is over
	static void stop(ClientUser &user, bool expired = false);
	/// Mutes a user who just appeared, if their temporary mute isn't over yet
	static void restore(ClientUser &user);
	/// Unmutes all users whose temporary mute is over
	static void expire();

	static QString formatEnd(const QDateTime &end);
};

#endif
