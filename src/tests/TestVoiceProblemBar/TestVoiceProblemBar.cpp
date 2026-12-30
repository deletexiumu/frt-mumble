// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "VoiceProblemBar.h"

#include <QtTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

class TestVoiceProblemBar : public QObject {
	Q_OBJECT

private:
	static VoiceProblemBar::Entry entry(unsigned int session, ChannelBadge::Types problems = ChannelBadge::Echo) {
		return { session, problems, QString::fromLatin1("User %1").arg(session), QLatin1String("detail") };
	}

	/// @returns The names in the rows from top to bottom
	static QStringList names(const VoiceProblemBar &bar) {
		QStringList result;
		for (const QObject *child : bar.widget()->children()) {
			if (const BadgeRow *row = qobject_cast< const BadgeRow * >(child)) {
				result << row->text();
			}
		}
		return result;
	}

private slots:
	void hiddenWithoutUsers() {
		QWidget window;
		QVBoxLayout layout(&window);
		VoiceProblemBar *bar = new VoiceProblemBar();
		layout.addWidget(bar);
		window.show();

		QVERIFY(!bar->isVisible());
		bar->setUsers({ entry(1) }, {});
		QVERIFY(bar->isVisible());
		bar->setUsers({}, { QLatin1String("Muted") });
		QVERIFY(bar->isVisible());
		bar->setUsers({}, {});
		QVERIFY(!bar->isVisible());
	}

	void newUsersAreAboveTheOthers() {
		VoiceProblemBar bar;
		bar.setUsers({ entry(3) }, { QLatin1String("Muted 1"), QLatin1String("Muted 2") });
		bar.setUsers({ entry(3), entry(1) }, { QLatin1String("Muted 1"), QLatin1String("Muted 2") });
		bar.setUsers({ entry(1), entry(2), entry(3) }, { QLatin1String("Muted 1"), QLatin1String("Muted 2") });

		QCOMPARE(names(bar), QStringList({ QLatin1String("User 2"), QLatin1String("User 1"), QLatin1String("User 3"),
										   QLatin1String("Muted 1, Muted 2") }));
	}

	void rowsAreKeptWithoutChanges() {
		VoiceProblemBar bar;
		bar.setUsers({ entry(1), entry(2) }, {});
		const QWidget *content = bar.widget();
		bar.setUsers({ entry(2), entry(1) }, {});
		QCOMPARE(bar.widget(), content);

		bar.setUsers({ entry(2), entry(1, ChannelBadge::Echo | ChannelBadge::Harsh) }, {});
		QVERIFY(bar.widget() != content);
	}

	void heightIsLimited() {
		VoiceProblemBar bar;
		QList< VoiceProblemBar::Entry > entries;
		int previousHeight = 0;
		for (unsigned int session = 1; session <= 5; ++session) {
			entries << entry(session);
			bar.setUsers(entries, {});
			QVERIFY(bar.height() > previousHeight);
			previousHeight = bar.height();
		}

		entries << entry(6);
		bar.setUsers(entries, {});
		QCOMPARE(bar.height(), previousHeight);
	}

	void requests() {
		VoiceProblemBar bar;
		bar.resize(400, 100);
		bar.setUsers({ entry(7) }, { QLatin1String("Muted") });
		bar.show();

		QSignalSpy clicked(&bar, &VoiceProblemBar::userClicked);
		QSignalSpy userMenu(&bar, &VoiceProblemBar::userMenuRequested);
		QSignalSpy muteMenu(&bar, &VoiceProblemBar::muteMenuRequested);
		QSignalSpy unmuteMenu(&bar, &VoiceProblemBar::unmuteMenuRequested);

		VoiceProblemRow *problem = bar.findChild< VoiceProblemRow * >();
		TemporaryMutesRow *muted = bar.findChild< TemporaryMutesRow * >();
		QVERIFY(problem);
		QVERIFY(muted);

		QTest::mouseClick(problem, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
		QCOMPARE(clicked.size(), 1);
		QCOMPARE(clicked[0][0].toUInt(), 7u);
		QCOMPARE(muteMenu.size(), 0);

		QTest::mouseClick(problem->findChild< QToolButton * >(), Qt::LeftButton);
		QCOMPARE(muteMenu.size(), 1);
		QCOMPARE(muteMenu[0][0].toUInt(), 7u);
		QCOMPARE(clicked.size(), 1);

		QContextMenuEvent contextMenu(QContextMenuEvent::Mouse, QPoint(5, 5), problem->mapToGlobal(QPoint(5, 5)));
		QCoreApplication::sendEvent(problem, &contextMenu);
		QCOMPARE(userMenu.size(), 1);
		QCOMPARE(userMenu[0][0].toUInt(), 7u);

		QTest::mouseClick(muted, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
		QTest::mouseClick(muted->findChild< QToolButton * >(), Qt::LeftButton);
		QCOMPARE(unmuteMenu.size(), 2);
	}
};

int main(int argc, char **argv) {
	// The rows are only looked at by the test, not by the user
	qputenv("QT_QPA_PLATFORM", "offscreen");

	QApplication app(argc, argv);
	TestVoiceProblemBar test;
	return QTest::qExec(&test, argc, argv);
}

#include "TestVoiceProblemBar.moc"
