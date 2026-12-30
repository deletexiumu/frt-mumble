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
	  m_users(&Global::get().s.os), m_clock(&Global::get().s.os.qrfTime), m_frameRateText(&Global::get().s.os.qrfFps),
	  m_dragHandle(m_users, { &m_clock, &m_frameRateText }) {
	setAttribute(Qt::WA_TranslucentBackground);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_QuitOnClose, false);
	// By default macOS hides tool windows while another application is active
	setAttribute(Qt::WA_MacAlwaysShowToolWindow);

	m_scene.addItem(&m_users);
	m_scene.addItem(&m_clock);
	m_scene.addItem(&m_frameRateText);

	connect(&m_dragHandle, &OverlayDragHandle::moved, this, &OverlayWindow::fitToContent);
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
	m_target = m_hiddenByUser ? std::nullopt : findTarget();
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

	m_users.updateUsers();

	if (Global::get().s.os.bTime) {
		m_clock.showText(QTime::currentTime().toString(), Global::get().s.os.qfTime, Global::get().s.os.qcTime);
	} else {
		m_clock.setVisible(false);
	}

	std::optional< int > frameRate;
	if (Global::get().s.os.bFps) {
		frameRate = m_frameRate.measure(m_target->id);
	} else {
		m_frameRate.stop();
	}
	if (frameRate) {
		m_frameRateText.showText(QString::number(*frameRate), Global::get().s.os.qfFps, Global::get().s.os.qcFps);
	} else {
		m_frameRateText.setVisible(false);
	}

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

	QRectF contentRect = m_users.sceneBoundingRect();
	for (const OverlayPositionableItem *text : { &m_clock, &m_frameRateText }) {
		if (text->isVisible()) {
			contentRect |= text->sceneBoundingRect();
		}
	}

	contentRect &= m_scene.sceneRect();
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
