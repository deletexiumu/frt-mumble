// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayWindow.h"

#include "DebugLog.h"
#include "Global.h"

#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>

#include <chrono>

OverlayWindow::OverlayWindow()
	: QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
						   | Qt::NoDropShadowWindowHint),
	  m_users(&Global::get().s.os), m_dragHandle(m_users) {
	setAttribute(Qt::WA_TranslucentBackground);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_QuitOnClose, false);
	// By default macOS hides tool windows while another application is active
	setAttribute(Qt::WA_MacAlwaysShowToolWindow);

	m_scene.addItem(&m_users);

	connect(&m_dragHandle, &OverlayDragHandle::changed, this, &OverlayWindow::fitToContent);
	connect(&m_scene, &QGraphicsScene::changed, this, [this]() { update(); });

	// The system doesn't notify us about windows of other applications being moved, resized or restacked
	connect(&m_refreshTimer, &QTimer::timeout, this, &OverlayWindow::refresh);
	m_refreshTimer.start(std::chrono::milliseconds(250));

	refresh();
}

void OverlayWindow::reset() {
	m_users.reset();
}

void OverlayWindow::toggleVisibility() {
	m_hiddenByUser = !m_hiddenByUser;
	refresh();
}

void OverlayWindow::refresh() {
	const std::optional< Target > previous = m_target;
	m_target                               = m_hiddenByUser ? std::nullopt : findTarget();
	if (DebugLog::enabled()) {
		const bool sameWindow = previous.has_value() == m_target.has_value()
								&& (!m_target
									|| (previous->id == m_target->id && previous->geometry == m_target->geometry
										&& previous->isApplicationActive == m_target->isApplicationActive));
		if (!sameWindow) {
			DebugLog::write("overlay", m_target ? QStringLiteral("Game window %1 at %2,%3 %4x%5, active %6")
													  .arg(m_target->id)
													  .arg(m_target->geometry.x())
													  .arg(m_target->geometry.y())
													  .arg(m_target->geometry.width())
													  .arg(m_target->geometry.height())
													  .arg(m_target->isApplicationActive ? 1 : 0)
												: QStringLiteral("No game window"));
		}
	}
	if (!m_target) {
		m_frameRate.stop();
		m_dragHandle.refresh(std::nullopt);
		hide();
		return;
	}

	const QScreen *screen = QGuiApplication::screenAt(m_target->geometry.center());
	if (!screen) {
		screen = QGuiApplication::primaryScreen();
	}

	// The scene uses device pixels in order to get sharp text on scaled displays
	m_pixelRatio          = screen ? screen->devicePixelRatio() : 1.0;
	const QSize sceneSize = (QSizeF(m_target->geometry.size()) * m_pixelRatio).toSize();
	if (sceneSize != m_sceneSize) {
		m_sceneSize = sceneSize;
		m_scene.setSceneRect(QRectF(QPointF(0, 0), sceneSize));
		m_users.reset();
	}

	if (Global::get().s.os.bFps) {
		m_users.setFrameRate(m_frameRate.measure(m_target->id));
	} else {
		m_frameRate.stop();
	}
	m_users.updateUsers();

	fitToContent();

	// While another application is active, its windows might cover the overlay
	m_dragHandle.refresh(m_target->isApplicationActive ? std::make_optional(m_target->geometry) : std::nullopt);
	if (m_dragHandle.isVisible()) {
		placeAbove(m_dragHandle.outline(), *m_target);
		placeAbove(m_dragHandle, *m_target);
	}
}

void OverlayWindow::fitToContent() {
	if (!m_target) {
		return;
	}

	const QRectF contentRect = m_users.sceneBoundingRect() & m_scene.sceneRect();
	if (contentRect.isEmpty()) {
		hide();
		return;
	}

	const QRect windowRect =
		QRectF(contentRect.topLeft() / m_pixelRatio, contentRect.size() / m_pixelRatio).toAlignedRect();
	const QRectF visibleSceneRect(QPointF(windowRect.topLeft()) * m_pixelRatio,
								  QSizeF(windowRect.size()) * m_pixelRatio);
	if (visibleSceneRect != m_visibleSceneRect) {
		m_visibleSceneRect = visibleSceneRect;
		update();
	}

	setGeometry(windowRect.translated(m_target->geometry.topLeft()));
	show();
	placeAbove(*this, *m_target);
}

void OverlayWindow::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	m_scene.render(&painter, rect(), m_visibleSceneRect, Qt::IgnoreAspectRatio);
}
