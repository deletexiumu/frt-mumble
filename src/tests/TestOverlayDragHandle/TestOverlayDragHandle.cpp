// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayDragHandle.h"
#include "OverlayPositionableItem.h"
#include "OverlayUserGroup.h"
#include "Global.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsScene>

#include <memory>

/// Half as large as the scene, like on a screen with a scale factor of 200 %
static const QRect GAME_WINDOW(100, 100, 600, 400);
static const QRectF SCENE(0, 0, 1200, 800);

class TestOverlayDragHandle : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;

	struct Fixture {
		QRectF clockPosition     = QRectF(0.5, 0.5, 0, 0);
		QRectF frameRatePosition = QRectF(0.1, 0.1, 0, 0);

		QGraphicsScene scene;
		OverlayUserGroup users;
		OverlayPositionableItem clock;
		OverlayPositionableItem frameRate;
		OverlayDragHandle handle;

		Fixture()
			: scene(SCENE), users(&Global::get().s.os), clock(&clockPosition), frameRate(&frameRatePosition),
			  handle(users, { &clock, &frameRate }) {
			scene.addItem(&users);
			scene.addItem(&clock);
			scene.addItem(&frameRate);

			clock.showText("12:34:56", QFont(), Qt::white);
			frameRate.showText("42", QFont(), Qt::white);
		}

		QPoint center(const QGraphicsItem &item) const {
			return GAME_WINDOW.topLeft() + (item.sceneBoundingRect().center() / 2).toPoint();
		}

		void hover(const QPoint &pos) {
			QCursor::setPos(pos);
			handle.refresh(GAME_WINDOW);
			QTest::qWait(350);
			handle.refresh(GAME_WINDOW);
		}

		void sendMouseEvent(QEvent::Type type, const QPoint &globalPos) {
			QMouseEvent event(type, handle.mapFromGlobal(globalPos), globalPos, Qt::LeftButton,
							  type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
			QCoreApplication::sendEvent(&handle, &event);
		}

		/// Drags the item on which the cursor rests using the button, which is on the left at the cursor's height
		void drag(const QPoint &offset) {
			const QPoint button(handle.x() + 13, QCursor::pos().y());
			sendMouseEvent(QEvent::MouseButtonPress, button);
			sendMouseEvent(QEvent::MouseMove, button + offset / 2);
			sendMouseEvent(QEvent::MouseMove, button + offset);
			sendMouseEvent(QEvent::MouseButtonRelease, button + offset);
		}
	};

private slots:
	void initTestCase() {
		const QString path               = m_dir.filePath("settings.json");
		Global::g_global_struct          = new Global(path);
		Global::get().s.settingsLocation = path;
	}

	void cleanupTestCase() {
		delete Global::g_global_struct;
		Global::g_global_struct = nullptr;
	}

	void appearsWhileHovered() {
		Fixture fixture;

		QCursor::setPos(fixture.center(fixture.clock));
		fixture.handle.refresh(GAME_WINDOW);
		// The cursor might only pass by
		QVERIFY(!fixture.handle.isVisible());

		fixture.hover(fixture.center(fixture.clock));
		QVERIFY(fixture.handle.isVisible());
		QVERIFY(fixture.handle.geometry().contains(fixture.center(fixture.clock)));

		fixture.hover(GAME_WINDOW.bottomRight());
		QVERIFY(!fixture.handle.isVisible());
	}

	void movesOnlyTheHoveredItem() {
		Fixture fixture;
		const QPointF clock     = fixture.clock.sceneBoundingRect().topLeft();
		const QPointF frameRate = fixture.frameRate.sceneBoundingRect().topLeft();
		QSignalSpy moved(&fixture.handle, &OverlayDragHandle::moved);

		fixture.hover(fixture.center(fixture.clock));
		fixture.drag(QPoint(50, -80));

		QCOMPARE(fixture.clock.sceneBoundingRect().topLeft(), clock + QPointF(100, -160));
		QCOMPARE(fixture.frameRate.sceneBoundingRect().topLeft(), frameRate);
		QCOMPARE(moved.count(), 2);
		QVERIFY(QFile::exists(Global::get().s.settingsLocation));
	}

	void staysInsideOfTheGame() {
		Fixture fixture;

		fixture.hover(fixture.center(fixture.frameRate));
		fixture.drag(QPoint(5000, 5000));

		QVERIFY(SCENE.contains(fixture.frameRate.sceneBoundingRect()));
		QVERIFY(fixture.frameRate.sceneBoundingRect().right() > SCENE.right() - 2);
		QVERIFY(fixture.frameRate.sceneBoundingRect().bottom() > SCENE.bottom() - 2);
	}

	void ignoresClicksBesideTheButton() {
		Fixture fixture;
		const QRectF clockPosition = fixture.clockPosition;
		const QPoint center        = fixture.center(fixture.clock);

		fixture.hover(center);
		fixture.sendMouseEvent(QEvent::MouseButtonPress, center);
		fixture.sendMouseEvent(QEvent::MouseMove, center + QPoint(50, 50));
		fixture.sendMouseEvent(QEvent::MouseButtonRelease, center + QPoint(50, 50));

		QCOMPARE(fixture.clockPosition, clockPosition);
	}

	void disappearsWithTheGame() {
		Fixture fixture;

		fixture.hover(fixture.center(fixture.clock));
		QVERIFY(fixture.handle.isVisible());

		fixture.handle.refresh(std::nullopt);
		QVERIFY(!fixture.handle.isVisible());

		// The game doesn't respond anymore, so there are no updates
		fixture.hover(fixture.center(fixture.clock));
		QVERIFY(fixture.handle.isVisible());
		QTRY_VERIFY(!fixture.handle.isVisible());
	}
};

int main(int argc, char **argv) {
	// The cursor has to be moved, which must neither depend on nor disturb the desktop
	qputenv("QT_QPA_PLATFORM", "offscreen");

	QApplication application(argc, argv);
	TestOverlayDragHandle test;

	return QTest::qExec(&test, argc, argv);
}

#include "TestOverlayDragHandle.moc"
