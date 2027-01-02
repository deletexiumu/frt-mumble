// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ListenOnly.h"

#include "ClientUser.h"
#include "Log.h"
#include "Global.h"

#include <QtCore/QReadLocker>

#include <algorithm>

QHash< QString, QString > ListenOnly::s_chosen;
std::atomic< bool > ListenOnly::s_active(false);

bool ListenOnly::Person::operator==(const Person &other) const {
	return name == other.name && online == other.online;
}

bool ListenOnly::isActive() {
	return s_active.load(std::memory_order_relaxed);
}

void ListenOnly::choose(ClientUser &user) {
	if (user.bListenOnly) {
		return;
	}

	const bool first = s_chosen.isEmpty();
	s_chosen.insert(key(user), user.qsName);
	user.bListenOnly = true;
	update();
	emit user.muteDeafStateChanged();

	if (first) {
		log([&]() {
			return tr("You now hear only %1, everyone else is muted.").arg(Log::formatClientUser(&user, Log::Target));
		});
	} else {
		log([&]() { return tr("You now also hear %1.").arg(Log::formatClientUser(&user, Log::Target)); });
	}
}

void ListenOnly::unchoose(ClientUser &user) {
	if (!user.bListenOnly) {
		return;
	}

	s_chosen.remove(key(user));
	user.bListenOnly = false;
	update();
	emit user.muteDeafStateChanged();

	if (s_chosen.isEmpty()) {
		log([&]() { return tr("You hear everyone again."); });
	} else {
		log([&]() {
			return tr("%1 is muted again like everyone else you don't listen only to.")
				.arg(Log::formatClientUser(&user, Log::Target));
		});
	}
}

void ListenOnly::clear() {
	if (s_chosen.isEmpty()) {
		return;
	}

	s_chosen.clear();

	QList< ClientUser * > chosenUsers;
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		for (ClientUser *user : ClientUser::c_qmUsers) {
			if (user->bListenOnly) {
				user->bListenOnly = false;
				chosenUsers << user;
			}
		}
	}
	update();

	for (ClientUser *user : chosenUsers) {
		emit user->muteDeafStateChanged();
	}

	log([]() { return tr("You hear everyone again."); });
}

void ListenOnly::restore(ClientUser &user) {
	if (user.bListenOnly || !s_chosen.contains(key(user))) {
		return;
	}

	s_chosen.insert(key(user), user.qsName);
	user.bListenOnly = true;
	emit user.muteDeafStateChanged();

	if (update()) {
		log([&]() {
			return tr("%1 is on the server, you hear only the users you chose again.")
				.arg(Log::formatClientUser(&user, Log::Target));
		});
	}
}

void ListenOnly::userLeft() {
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		for (auto it = s_chosen.begin(); it != s_chosen.end();) {
			// Users without a certificate can't be recognized when they come back
			const bool forget =
				it.key().startsWith(QLatin1String("session:"))
				&& std::none_of(ClientUser::c_qmUsers.cbegin(), ClientUser::c_qmUsers.cend(),
								[&it](const ClientUser *user) { return user->bListenOnly && key(*user) == it.key(); });
			if (forget) {
				it = s_chosen.erase(it);
			} else {
				++it;
			}
		}
	}

	// While disconnecting, all users leave
	const bool disconnecting = Global::get().uiSession == 0;
	if (update() && !isActive() && !disconnecting) {
		log([&]() {
			return tr(
				"None of the users you listen only to is on the server anymore, you hear everyone until one of them "
				"is back.");
		});
	}
}

QList< ListenOnly::Person > ListenOnly::chosen() {
	QList< Person > people;
	QHash< QString, QString > offline = s_chosen;
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		for (const ClientUser *user : ClientUser::c_qmUsers) {
			if (user->bListenOnly) {
				offline.remove(key(*user));
				people.append({ user->qsName, true });
			}
		}
	}
	for (const QString &name : offline) {
		people.append({ name, false });
	}

	std::sort(people.begin(), people.end(),
			  [](const Person &lhs, const Person &rhs) { return QString::localeAwareCompare(lhs.name, rhs.name) < 0; });

	return people;
}

QString ListenOnly::key(const ClientUser &user) {
	if (user.qsHash.isEmpty()) {
		// Users without a certificate can only be recognized while they stay connected
		return QString::fromLatin1("session:%1").arg(user.uiSession);
	}
	return user.qsHash;
}

bool ListenOnly::update() {
	bool active = false;
	{
		QReadLocker lock(&ClientUser::c_qrwlUsers);
		active = std::any_of(ClientUser::c_qmUsers.cbegin(), ClientUser::c_qmUsers.cend(),
							 [](const ClientUser *user) { return user->bListenOnly; });
	}

	return s_active.exchange(active, std::memory_order_relaxed) != active;
}

void ListenOnly::log(const std::function< QString() > &message) {
	if (Global::get().l) {
		Global::get().l->log(Log::Information, message());
	}
}
