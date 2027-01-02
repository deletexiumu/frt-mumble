// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ClientUser.h"
#include "ListenOnly.h"
#include "ListenOnlyBar.h"
#include "Global.h"

#include <QtCore/QTemporaryDir>
#include <QtTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QVBoxLayout>

class TestListenOnly : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;
	unsigned int m_nextSession = 2;

	ClientUser *join(const QString &name, const QString &hash) {
		ClientUser *user = ClientUser::add(m_nextSession++);
		user->qsName     = name;
		user->qsHash     = hash;
		ListenOnly::restore(*user);
		return user;
	}

	static void leave(ClientUser *user) {
		ClientUser::remove(user);
		delete user;
		ListenOnly::userLeft();
	}

	static QStringList heard(const QList< ClientUser * > &users) {
		QStringList names;
		for (const ClientUser *user : users) {
			if (!user->isSilenced()) {
				names << user->qsName;
			}
		}
		return names;
	}

private slots:
	void initTestCase() {
		Global::g_global_struct = new Global(m_dir.filePath("settings.json"));
		// The local user
		ClientUser::add(1);
		Global::get().uiSession = 1;
	}

	void cleanup() {
		ListenOnly::clear();
		QList< ClientUser * > others;
		{
			QReadLocker lock(&ClientUser::c_qrwlUsers);
			for (ClientUser *user : ClientUser::c_qmUsers) {
				if (user->uiSession != 1) {
					others << user;
				}
			}
		}
		for (ClientUser *user : others) {
			leave(user);
		}
	}

	void cleanupTestCase() {
		Global::get().uiSession = 0;
		ClientUser *self        = ClientUser::get(1);
		ClientUser::remove(self);
		delete self;
		delete Global::g_global_struct;
		Global::g_global_struct = nullptr;
	}

	void everyoneIsHeardByDefault() {
		const QList< ClientUser * > users = { join("A", "a"), join("B", "b") };
		QVERIFY(!ListenOnly::isActive());
		QCOMPARE(heard(users), QStringList({ "A", "B" }));
	}

	void onlyTheChosenUsersAreHeard() {
		ClientUser *a = join("A", "a");
		ClientUser *b = join("B", "b");
		ClientUser *c = join("C", "c");

		ListenOnly::choose(*a);
		QVERIFY(ListenOnly::isActive());
		QCOMPARE(heard({ a, b, c }), QStringList({ "A" }));
		// The local user's own audio, e.g. in loopback mode, is not affected
		QVERIFY(!ClientUser::get(1)->isSilenced());

		ListenOnly::choose(*c);
		QCOMPARE(heard({ a, b, c }), QStringList({ "A", "C" }));

		ListenOnly::unchoose(*a);
		QCOMPARE(heard({ a, b, c }), QStringList({ "C" }));

		ListenOnly::unchoose(*c);
		QVERIFY(!ListenOnly::isActive());
		QCOMPARE(heard({ a, b, c }), QStringList({ "A", "B", "C" }));
		QVERIFY(ListenOnly::chosen().isEmpty());
	}

	void localMuteStillApplies() {
		ClientUser *a = join("A", "a");
		ListenOnly::choose(*a);
		a->setLocalMute(true);
		QVERIFY(a->isSilenced());
	}

	void everyoneIsHeardWhileTheChosenAreAway() {
		ClientUser *a = join("A", "a");
		ClientUser *b = join("B", "b");
		ListenOnly::choose(*a);

		leave(a);
		QVERIFY(!ListenOnly::isActive());
		QCOMPARE(heard({ b }), QStringList({ "B" }));
		QCOMPARE(ListenOnly::chosen(), QList< ListenOnly::Person >({ { "A", false } }));

		// Reconnecting gives them a new session
		a = join("A", "a");
		QVERIFY(ListenOnly::isActive());
		QCOMPARE(heard({ a, b }), QStringList({ "A" }));
		QCOMPARE(ListenOnly::chosen(), QList< ListenOnly::Person >({ { "A", true } }));
	}

	void clearForgetsAwayUsers() {
		ClientUser *a = join("A", "a");
		ListenOnly::choose(*a);
		leave(a);

		ListenOnly::clear();
		QVERIFY(ListenOnly::chosen().isEmpty());
		a = join("A", "a");
		QVERIFY(!a->bListenOnly);
		QVERIFY(!ListenOnly::isActive());
	}

	void usersWithoutCertificateAreForgottenWhenLeaving() {
		ClientUser *anonymous = join("Anonymous", QString());
		ClientUser *b         = join("B", "b");
		ListenOnly::choose(*anonymous);
		ListenOnly::choose(*b);

		leave(anonymous);
		QCOMPARE(ListenOnly::chosen(), QList< ListenOnly::Person >({ { "B", true } }));
	}

	void disconnectingKeepsTheChoice() {
		ClientUser *a = join("A", "a");
		ListenOnly::choose(*a);

		Global::get().uiSession = 0;
		leave(a);
		Global::get().uiSession = 1;
		QCOMPARE(ListenOnly::chosen(), QList< ListenOnly::Person >({ { "A", false } }));

		a = join("A", "a");
		QVERIFY(a->bListenOnly);
	}

	void barShowsTheChosenUsers() {
		QWidget window;
		QVBoxLayout layout(&window);
		ListenOnlyBar *bar = new ListenOnlyBar();
		layout.addWidget(bar);
		window.show();

		QVERIFY(!bar->isVisible());
		bar->setPeople({ { "A", true }, { "B", false } });
		QVERIFY(bar->isVisible());
		const QList< BadgeRow * > rows = bar->findChildren< BadgeRow * >();
		QCOMPARE(rows.size(), 1);
		QVERIFY(rows[0]->text().startsWith("A, B"));
		bar->setPeople({});
		QVERIFY(!bar->isVisible());
	}
};

QTEST_MAIN(TestListenOnly)
#include "TestListenOnly.moc"
