// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayDragHandle.h"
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
		OverlaySettings settings;
		QGraphicsScene scene;
		OverlayUserGroup overlay;
		OverlayDragHandle handle;

		Fixture() : scene(SCENE), overlay(&settings), handle(overlay) {
			settings.bTime = true;
			settings.bFps  = true;
			settings.fX    = 0.5f;
			settings.fY    = 0.5f;

			scene.addItem(&overlay);
			overlay.setFrameRate(60);
			overlay.updateUsers();
		}

		QPoint center() const { return GAME_WINDOW.topLeft() + (overlay.sceneBoundingRect().center() / 2).toPoint(); }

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

		/// Drags the overlay using the button
		void drag(const QPoint &offset) {
			const QPoint button = handle.geometry().center();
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

		QCursor::setPos(fixture.center());
		fixture.handle.refresh(GAME_WINDOW);
		// The cursor might only pass by
		QVERIFY(!fixture.handle.isVisible());

		fixture.hover(fixture.center());
		QVERIFY(fixture.handle.isVisible());
		QVERIFY(fixture.handle.outline().isVisible());
		QVERIFY(fixture.handle.outline().geometry().contains(fixture.center()));

		fixture.hover(GAME_WINDOW.bottomRight());
		QVERIFY(!fixture.handle.isVisible());
		QVERIFY(!fixture.handle.outline().isVisible());
	}

	void movesTheOverlay() {
		Fixture fixture;
		const QPointF start = fixture.overlay.sceneBoundingRect().topLeft();
		QSignalSpy moved(&fixture.handle, &OverlayDragHandle::moved);

		fixture.hover(fixture.center());
		fixture.drag(QPoint(50, -80));

		// Positions get rounded to whole pixels
		const QPointF difference = fixture.overlay.sceneBoundingRect().topLeft() - start - QPointF(100, -160);
		QVERIFY(difference.manhattanLength() <= 2);
		QVERIFY(fixture.settings.fX > 0.5f);
		QVERIFY(fixture.settings.fY < 0.5f);
		QCOMPARE(moved.count(), 2);
		QVERIFY(QFile::exists(Global::get().s.settingsLocation));
	}

	void canBeMovedAgain() {
		Fixture fixture;

		fixture.hover(fixture.center());
		fixture.drag(QPoint(50, -80));
		fixture.hover(GAME_WINDOW.bottomRight());
		fixture.hover(fixture.center());
		const QPointF start = fixture.overlay.sceneBoundingRect().topLeft();
		fixture.drag(QPoint(-50, 80));

		const QPointF difference = fixture.overlay.sceneBoundingRect().topLeft() - start - QPointF(-100, 160);
		QVERIFY(difference.manhattanLength() <= 2);
	}

	void staysInsideOfTheGame() {
		Fixture fixture;

		fixture.hover(fixture.center());
		fixture.drag(QPoint(5000, 5000));

		const QRectF overlay = fixture.overlay.sceneBoundingRect();
		QVERIFY(SCENE.adjusted(-2, -2, 2, 2).contains(overlay));
		QVERIFY(overlay.right() > SCENE.right() - 10);
		QVERIFY(overlay.bottom() > SCENE.bottom() - 10);
	}

	void showsOnlyWhatIsEnabled() {
		Fixture fixture;
		const QRectF both = fixture.overlay.sceneBoundingRect();

		fixture.settings.bTime = false;
		fixture.overlay.updateUsers();
		const QRectF frameRate = fixture.overlay.sceneBoundingRect();
		QVERIFY(!frameRate.isEmpty());
		QVERIFY(frameRate.width() < both.width() / 2);

		// The frame rate is unknown
		fixture.overlay.setFrameRate(std::nullopt);
		fixture.overlay.updateUsers();
		QVERIFY(fixture.overlay.sceneBoundingRect().isEmpty());

		// There is nothing to move
		fixture.hover(GAME_WINDOW.center());
		QVERIFY(!fixture.handle.isVisible());
	}

	void leavesClicksOnTheOverlayToTheGame() {
		Fixture fixture;

		fixture.hover(fixture.center());

		QVERIFY(!fixture.handle.geometry().intersects(fixture.handle.outline().geometry()));
		QVERIFY(fixture.handle.outline().windowFlags().testFlag(Qt::WindowTransparentForInput));
	}

	void disappearsWithTheGame() {
		Fixture fixture;

		fixture.hover(fixture.center());
		QVERIFY(fixture.handle.isVisible());

		fixture.handle.refresh(std::nullopt);
		QVERIFY(!fixture.handle.isVisible());

		// The game doesn't respond anymore, so there are no updates
		fixture.hover(fixture.center());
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
