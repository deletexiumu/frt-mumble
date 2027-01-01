// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LISTENONLY_H_
#define MUMBLE_MUMBLE_LISTENONLY_H_

#include <QtCore/QCoreApplication>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QString>

#include <atomic>
#include <functional>

class ClientUser;

/// Lets the local user hear only a few chosen users, e.g. the commanders of a fleet, while everyone else is muted
/// locally. The choice lasts until the client quits and is kept by certificate hash, so it survives reconnects. While
/// none of the chosen users is on the server, everyone is heard.
class ListenOnly {
	Q_DECLARE_TR_FUNCTIONS(ListenOnly)

public:
	struct Person {
		QString name;
		bool online;

		bool operator==(const Person &other) const;
	};

	/// @returns Whether the users who aren't chosen are muted. Safe to call from the audio thread.
	static bool isActive();

	static void choose(ClientUser &user);
	static void unchoose(ClientUser &user);
	/// Forgets all chosen users, so that everyone is heard again
	static void clear();
	/// Chooses a user who appeared on the server again, if they were chosen before
	static void restore(ClientUser &user);
	/// Updates whether the others are muted after a user left the server
	static void userLeft();

	/// @returns The chosen users, sorted by name
	static QList< Person > chosen();

private:
	/// Maps the key of each chosen user to their last known name
	static QHash< QString, QString > s_chosen;
	static std::atomic< bool > s_active;

	static QString key(const ClientUser &user);
	/// Sets whether the others are muted, depending on whether any chosen user is on the server
	///
	/// @returns Whether this changed
	static bool update();
	/// @param message Only called if there is a log, as its user links need a connection
	static void log(const std::function< QString() > &message);
};

#endif
