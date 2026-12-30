// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayWindow.h"

#include "Global.h"

#include <QtCore/QTime>
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>

#include <chrono>

OverlayWindow::OverlayWindow()
	: QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
						   | Qt::NoDropShadowWindowHint),
	  m_users(&Global::get().s.os), m_clock(&Global::get().s.os.qrfTime) {
	setAttribute(Qt::WA_TranslucentBackground);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_QuitOnClose, false);
	// By default macOS hides tool windows while another application is active
	setAttribute(Qt::WA_MacAlwaysShowToolWindow);

	m_scene.addItem(&m_users);
	m_scene.addItem(&m_clock);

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
	const std::optional< Target > target = m_hiddenByUser ? std::nullopt : findTarget();
	if (!target) {
		hide();
		return;
	}

	const QScreen *screen = QGuiApplication::screenAt(target->geometry.center());
	if (!screen) {
		screen = QGuiApplication::primaryScreen();
	}

	// The scene uses device pixels in order to get sharp text on scaled displays
	const qreal pixelRatio = screen ? screen->devicePixelRatio() : 1.0;
	const QSize sceneSize  = (QSizeF(target->geometry.size()) * pixelRatio).toSize();
	if (sceneSize != m_sceneSize) {
		m_sceneSize = sceneSize;
		m_scene.setSceneRect(QRectF(QPointF(0, 0), sceneSize));
		m_users.reset();
	}

	m_users.updateUsers();

	QRectF contentRect = m_users.sceneBoundingRect();
	if (Global::get().s.os.bTime) {
		m_clock.showText(QTime::currentTime().toString(), Global::get().s.os.qfTime, Global::get().s.os.qcTime);
		contentRect |= m_clock.sceneBoundingRect();
	} else {
		m_clock.setVisible(false);
	}

	contentRect &= m_scene.sceneRect();
	if (contentRect.isEmpty()) {
		hide();
		return;
	}

	const QRect windowRect =
		QRectF(contentRect.topLeft() / pixelRatio, contentRect.size() / pixelRatio).toAlignedRect();
	const QRectF visibleSceneRect(QPointF(windowRect.topLeft()) * pixelRatio, QSizeF(windowRect.size()) * pixelRatio);
	if (visibleSceneRect != m_visibleSceneRect) {
		m_visibleSceneRect = visibleSceneRect;
		update();
	}

	setGeometry(windowRect.translated(target->geometry.topLeft()));
	show();
	placeAbove(*target);
}

void OverlayWindow::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	m_scene.render(&painter, rect(), m_visibleSceneRect, Qt::IgnoreAspectRatio);
}
