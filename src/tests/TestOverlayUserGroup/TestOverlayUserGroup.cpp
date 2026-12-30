// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Channel.h"
#include "ChannelListenerManager.h"
#include "ClientUser.h"
#include "JSONSerialization.h"
#include "OverlayText.h"
#include "OverlayUser.h"
#include "OverlayUserGroup.h"
#include "Global.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest>
#include <QtWidgets/QApplication>

static const QRectF SCENE(0, 0, 1600, 1000);
static const QString SHORT_NAME = QStringLiteral("Ann");
static const QString LONG_NAME  = QStringLiteral("FRT-EXAMPLE-Somebody/Main Character/Second Character");

class TestOverlayUserGroup : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;
	Channel *m_channel = nullptr;

	struct Fixture {
		OverlaySettings settings;
		OverlayScene scene;
		OverlayUserGroup overlay;
		QImage image;

		Fixture() : overlay(&settings), image(SCENE.size().toSize(), QImage::Format_ARGB32_Premultiplied) {
			scene.setSceneRect(SCENE);
			settings.osShow = OverlaySettings::HomeChannel;
			settings.fX     = 0;
			scene.addItem(&overlay);
		}

		QList< OverlayUser * > users() const {
			QList< OverlayUser * > users;
			for (QGraphicsItem *item : overlay.childItems()) {
				if (item->type() == OverlayUser::Type) {
					users << static_cast< OverlayUser * >(item);
				}
			}
			return users;
		}

		int longestName() const {
			int width = 0;
			for (const OverlayUser *user : users()) {
				width = qMax(width, user->nameWidth());
			}
			return width;
		}

		QList< QGraphicsPixmapItem * > headings() const {
			QList< QGraphicsPixmapItem * > headings;
			for (QGraphicsItem *item : overlay.childItems()) {
				if (item->type() == QGraphicsPixmapItem::Type && item->isVisible()) {
					headings << static_cast< QGraphicsPixmapItem * >(item);
				}
			}
			std::sort(headings.begin(), headings.end(),
					  [](const auto *first, const auto *second) { return first->y() < second->y(); });
			return headings;
		}

		qreal scale() const { return SCENE.height() * settings.fZoom; }

		void draw() {
			QPainter painter(&image);
			scene.render(&painter);
		}

		int fullWidth(const QString &name) const {
			const qreal height = settings.qrfUserName.height() * scale();
			return OverlayTextLine(name, settings.qfUserName)
				.createPixmap(100000, static_cast< unsigned int >(height + 0.5), Qt::white)
				.width();
		}
	};

	void setNames(const QStringList &names) {
		while (!m_channel->qlUsers.isEmpty()) {
			ClientUser *user = static_cast< ClientUser * >(m_channel->qlUsers.first());
			ClientUser::remove(user);
			delete user;
		}
		unsigned int session = 1;
		for (const QString &name : names) {
			ClientUser *user = ClientUser::add(session++);
			user->qsName     = name;
			m_channel->addClientUser(user);
		}
		Global::get().uiSession = 1;
	}

private slots:
	void initTestCase() {
		Global::g_global_struct = new Global(m_dir.filePath("settings.json"));
		m_channel               = Channel::add(0, "Root");
	}

	void cleanupTestCase() {
		setNames({});
		Channel::remove(m_channel);
		delete m_channel;
		delete Global::g_global_struct;
		Global::g_global_struct = nullptr;
	}

	void shortNamesKeepTheConfiguredWidth() {
		setNames({ SHORT_NAME });
		Fixture fixture;
		fixture.overlay.updateUsers();

		const OverlayUserLayout configured(fixture.settings, fixture.scale());
		QCOMPARE(configured.name, OverlayUser::scaledRect(fixture.settings.qrfUserName, fixture.scale()));

		const OverlayUserLayout layout(fixture.settings, fixture.scale(), fixture.longestName());
		QCOMPARE(layout.name, configured.name);
		QCOMPARE(layout.mutedDeafened, configured.mutedDeafened);
	}

	void longNamesAreComplete() {
		setNames({ SHORT_NAME, LONG_NAME });
		Fixture fixture;
		fixture.overlay.updateUsers();

		const int width = fixture.fullWidth(LONG_NAME);
		QVERIFY(width > fixture.settings.qrfUserName.width() * fixture.scale());
		QCOMPARE(fixture.longestName(), width);

		// All lines are equally wide
		const QList< OverlayUser * > users = fixture.users();
		QCOMPARE(users.size(), 2);
		QCOMPARE(users[0]->boundingRect().right(), users[1]->boundingRect().right());
		QVERIFY(users[0]->boundingRect().width() > width);
	}

	void becomesNarrowAgain() {
		setNames({ SHORT_NAME });
		Fixture fixture;
		fixture.overlay.updateUsers();
		const qreal width = fixture.overlay.sceneBoundingRect().width();

		setNames({ SHORT_NAME, LONG_NAME });
		fixture.overlay.updateUsers();
		QVERIFY(fixture.overlay.sceneBoundingRect().width() > width);

		setNames({ SHORT_NAME });
		fixture.overlay.updateUsers();
		QCOMPARE(fixture.overlay.sceneBoundingRect().width(), width);
	}

	void usersCanLeaveAfterTheirBoxBecameNarrower() {
		setNames({ SHORT_NAME, QStringLiteral("Bob"), LONG_NAME.repeated(3) });
		ClientUser *bob      = ClientUser::get(2);
		ClientUser *longName = ClientUser::get(3);
		Fixture fixture;
		fixture.overlay.updateUsers();
		fixture.draw();

		// Without the long name, the boxes of the others become narrower
		m_channel->removeUser(longName);
		fixture.overlay.updateUsers();
		fixture.draw();

		// Bob disappears from the overlay and then leaves the server
		m_channel->removeUser(bob);
		fixture.overlay.updateUsers();
		const qsizetype shown = fixture.users().size();
		ClientUser::remove(bob);
		delete bob;

		fixture.draw();

		ClientUser::remove(longName);
		delete longName;
		QCOMPARE(shown, 1);
	}

	void staysInsideOfTheGame_data() {
		QTest::addColumn< unsigned int >("columns");
		QTest::addColumn< QString >("name");

		QTest::newRow("long name at the right edge") << 1u << LONG_NAME;
		QTest::newRow("wider than the game") << 1u << LONG_NAME.repeated(10);
		QTest::newRow("two columns") << 2u << LONG_NAME.repeated(10);
	}

	void staysInsideOfTheGame() {
		QFETCH(unsigned int, columns);
		QFETCH(QString, name);

		setNames({ name, name + "2", name + "3" });
		Fixture fixture;
		fixture.settings.fX        = 1;
		fixture.settings.uiColumns = columns;
		fixture.overlay.updateUsers();

		// The borders of the boxes stick out a little
		const QRectF overlay = fixture.overlay.sceneBoundingRect();
		QVERIFY2(SCENE.adjusted(-3, -3, 3, 3).contains(overlay), QTest::toString(overlay));
	}

	void allianceIsHidden_data() {
		QTest::addColumn< QString >("name");
		QTest::addColumn< QString >("displayed");

		QTest::newRow("alliance and corporation") << "FRT-CORP-Somebody/Main Character"
												  << "CORP-Somebody/Main Character";
		QTest::newRow("dots") << "FRT-.C.RP-Somebody"
							  << ".C.RP-Somebody";
		QTest::newRow("Chinese name") << QStringLiteral("TEST-CORP-\u6f2b\u753b/Main")
									  << QStringLiteral("CORP-\u6f2b\u753b/Main");
		QTest::newRow("spaces") << "FRT - CORP - Somebody"
								<< "CORP - Somebody";
		QTest::newRow("hyphen in the name") << "FRT-CORP-Mary-Ann"
											<< "CORP-Mary-Ann";
		QTest::newRow("no corporation") << "FRT-Somebody"
										<< "FRT-Somebody";
		QTest::newRow("no name") << "FRT-CORP-"
								 << "FRT-CORP-";
		QTest::newRow("no tickers") << "Ann-Marie-Smith"
									<< "Ann-Marie-Smith";
		QTest::newRow("no hyphen") << "Somebody"
								   << "Somebody";
	}

	void allianceIsHidden() {
		QFETCH(QString, name);
		QFETCH(QString, displayed);

		QCOMPARE(OverlayUser::withoutAlliance(name), displayed);
	}

	void channelsHaveHeadings() {
		setNames({ SHORT_NAME, LONG_NAME, QStringLiteral("Bob") });
		Channel *other = Channel::add(1, "Other");
		m_channel->addChannel(other);
		Fixture fixture;
		fixture.settings.osShow = OverlaySettings::Active;
		for (unsigned int session : { 2u, 3u }) {
			ClientUser::get(session)->setTalking(Settings::Talking);
		}

		// Everybody is in the own channel and no other one can be heard
		fixture.overlay.updateUsers();
		QCOMPARE(fixture.users().size(), 3);
		QCOMPARE(fixture.headings().size(), 0);
		const qreal width = fixture.overlay.sceneBoundingRect().width();

		// The own channel gets a heading as soon as somebody else could be heard
		Global::get().channelListenerManager->addListener(1, 1);
		fixture.overlay.updateUsers();
		QCOMPARE(fixture.headings().size(), 1);

		other->addClientUser(ClientUser::get(2));
		fixture.overlay.updateUsers();
		QCOMPARE(fixture.headings().size(), 2);
		// Rounding and the borders of the boxes
		QVERIFY(qAbs(fixture.overlay.sceneBoundingRect().width() - width) <= 2);

		const qreal secondHeading = fixture.headings()[1]->y();
		int above                 = 0;
		for (const OverlayUser *user : fixture.users()) {
			above += user->y() < secondHeading;
		}
		QCOMPARE(above, 2);

		fixture.settings.bGroupByChannel = false;
		fixture.overlay.updateUsers();
		QCOMPARE(fixture.headings().size(), 0);
		fixture.draw();

		Global::get().channelListenerManager->removeListener(1, 1);
		m_channel->addClientUser(ClientUser::get(2));
		setNames({});
		Channel::remove(other);
		delete other;
	}

	void oldPresetGetsReplaced() {
		const OverlaySettings current;

		nlohmann::json json = current;
		json.erase("group_by_channel");
		json.erase("hide_alliance");
		json["username_rectangle"]  = QRectF(0.015625, -0.015625, 0.25, 0.03125);
		json["mute_deaf_rectangle"] = QRectF(0.234375, -0.015625, 0.03125, 0.03125);
		json["mute_deaf_alignment"] = static_cast< int >(Qt::AlignRight | Qt::AlignVCenter);
		QVERIFY(json.get< OverlaySettings >() == current);

		// Areas that have been changed by the user
		const QRectF name(0.015625, -0.015625, 0.5, 0.03125);
		json["username_rectangle"]    = name;
		json["show_channel"]          = true;
		const OverlaySettings changed = json;
		QCOMPARE(changed.qrfUserName, name);
		QVERIFY(changed.qrfMutedDeafened != current.qrfMutedDeafened);
		QVERIFY(!changed.bGroupByChannel);
	}

	void iconDoesNotCoverTheName_data() {
		QTest::addColumn< int >("alignment");
		QTest::addColumn< QRectF >("icon");

		const QRectF right(0.234375, -0.015625, 0.03125, 0.03125);
		const QRectF left(0.015625, -0.015625, 0.03125, 0.03125);
		QTest::newRow("left") << static_cast< int >(Qt::AlignLeft) << right;
		QTest::newRow("right") << static_cast< int >(Qt::AlignRight) << left;
		QTest::newRow("center, icon on the right") << static_cast< int >(Qt::AlignHCenter) << right;
		QTest::newRow("center, icon on the left") << static_cast< int >(Qt::AlignHCenter) << left;
	}

	void iconDoesNotCoverTheName() {
		QFETCH(int, alignment);
		QFETCH(QRectF, icon);

		OverlaySettings settings;
		settings.qrfUserName      = QRectF(0.015625, -0.015625, 0.25, 0.03125);
		settings.qaUserName       = static_cast< Qt::Alignment >(alignment) | Qt::AlignVCenter;
		settings.qrfMutedDeafened = icon;

		for (const int width : { 230, 260, 700 }) {
			const OverlayUserLayout layout(settings, 1000, width);
			const QRectF text(0, 0, width, layout.name.height());
			// Positions get rounded to whole pixels, negative ones by up to 1.5
			const QRectF name = text.translated(OverlayUser::alignedPosition(layout.name, text, settings.qaUserName))
									.adjusted(2, 2, -2, -2);

			QVERIFY(!name.intersects(layout.mutedDeafened));
			QVERIFY(!name.intersects(layout.avatar));
			QVERIFY(layout.boundingRect().contains(name));
		}
	}
};

int main(int argc, char **argv) {
	qputenv("QT_QPA_PLATFORM", "offscreen");

	QApplication application(argc, argv);
	TestOverlayUserGroup test;

	return QTest::qExec(&test, argc, argv);
}

#include "TestOverlayUserGroup.moc"
