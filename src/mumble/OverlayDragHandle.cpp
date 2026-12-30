// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayDragHandle.h"

#include "OverlayPositionableItem.h"
#include "OverlayUserGroup.h"
#include "Global.h"

#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QGraphicsScene>

#include <algorithm>
#include <chrono>

/// How long the cursor has to rest on the overlay for the button to appear, in milliseconds
static constexpr int HOVER_DELAY = 300;
/// How far the cursor may leave the outline and the button without making them disappear
static constexpr int LEAVE_MARGIN = 12;
static constexpr int BUTTON_SIZE  = 26;
static constexpr int SPACING      = 4;

/// @returns The value of the range that is closest to the given one, or its minimum if the range is empty
template< typename T > static T clampToRange(T value, T minimum, T maximum) {
	return std::max(minimum, std::min(value, maximum));
}

static constexpr Qt::WindowFlags WINDOW_FLAGS = Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
												| Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint;

static void setWindowAttributes(QWidget &window) {
	window.setAttribute(Qt::WA_TranslucentBackground);
	window.setAttribute(Qt::WA_ShowWithoutActivating);
	window.setAttribute(Qt::WA_QuitOnClose, false);
	// By default macOS hides tool windows while another application is active
	window.setAttribute(Qt::WA_MacAlwaysShowToolWindow);
}

static QPen framePen(bool highlighted) {
	return QPen(QColor(255, 255, 255, highlighted ? 230 : 130), 1);
}

OverlayDragOutline::OverlayDragOutline() : QWidget(nullptr, WINDOW_FLAGS | Qt::WindowTransparentForInput) {
	setWindowAttributes(*this);
}

void OverlayDragOutline::setHighlighted(bool highlighted) {
	if (highlighted != m_highlighted) {
		m_highlighted = highlighted;
		update();
	}
}

void OverlayDragOutline::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);

	// The dark line underneath keeps the outline visible on bright backgrounds
	const QRectF outline = QRectF(rect()).adjusted(1, 1, -1, -1);
	painter.setPen(QPen(QColor(0, 0, 0, 140), 2));
	painter.drawRoundedRect(outline, 4, 4);
	painter.setPen(framePen(m_highlighted));
	painter.drawRoundedRect(outline, 4, 4);
}

OverlayDragHandle::OverlayDragHandle(OverlayUserGroup &users, const QList< OverlayPositionableItem * > &texts)
	: QWidget(nullptr, WINDOW_FLAGS), m_users(users), m_texts(texts) {
	setWindowAttributes(*this);
	setCursor(Qt::SizeAllCursor);

	m_watchdog.setSingleShot(true);
	m_watchdog.setInterval(std::chrono::seconds(2));
	connect(&m_watchdog, &QTimer::timeout, this, &OverlayDragHandle::dismiss);
}

QRectF OverlayDragHandle::sceneRect() const {
	return m_users.scene()->sceneRect();
}

QRect OverlayDragHandle::toDesktop(const QRectF &rect) const {
	const QRectF scene     = sceneRect();
	const qreal horizontal = m_gameWindow.width() / scene.width();
	const qreal vertical   = m_gameWindow.height() / scene.height();

	return QRectF(rect.x() * horizontal, rect.y() * vertical, rect.width() * horizontal, rect.height() * vertical)
		.toAlignedRect()
		.translated(m_gameWindow.topLeft());
}

QGraphicsItem *OverlayDragHandle::itemAt(const QPoint &desktopPos) const {
	for (OverlayPositionableItem *text : m_texts) {
		if (text->isVisible() && toDesktop(text->sceneBoundingRect()).contains(desktopPos)) {
			return text;
		}
	}

	return toDesktop(m_users.sceneBoundingRect()).contains(desktopPos) ? &m_users : nullptr;
}

void OverlayDragHandle::refresh(const std::optional< QRect > &gameWindow) {
	if (!gameWindow || sceneRect().isEmpty()) {
		dismiss();
		return;
	}
	m_gameWindow = *gameWindow;
	m_watchdog.start();

	if (m_dragging) {
		place();
		return;
	}

	const QPoint cursor = QCursor::pos();

	if (m_item) {
		const QRect area = geometry() | m_outline.geometry();
		if (area.marginsAdded({ LEAVE_MARGIN, LEAVE_MARGIN, LEAVE_MARGIN, LEAVE_MARGIN }).contains(cursor)) {
			place();
			return;
		}
		dismiss();
	}

	QGraphicsItem *item = itemAt(cursor);
	if (item != m_hoveredItem) {
		m_hoveredItem = item;
		m_hoverTimer.start();
	}

	if (m_hoveredItem && m_hoverTimer.hasExpired(HOVER_DELAY)) {
		m_item         = m_hoveredItem;
		m_buttonOffset = cursor.y() - toDesktop(m_item->sceneBoundingRect()).top();
		place();
		m_outline.show();
		show();
	}
}

void OverlayDragHandle::place() {
	// The list of users is empty while nobody is talking. Don't take the button away just when the user reaches for it.
	const QRectF itemRect = m_item->sceneBoundingRect();
	if (!m_dragging && !itemRect.isEmpty()) {
		m_itemRect = itemRect;
	}

	const QRect outline = toDesktop(m_itemRect).adjusted(-2, -2, 2, 2);

	// Prefer the left-hand side, where the names of the users begin
	int buttonX = outline.left() - SPACING - BUTTON_SIZE;
	if (buttonX < m_gameWindow.left()) {
		buttonX = outline.right() + 1 + SPACING;
	}
	const int buttonY = clampToRange(outline.top() + m_buttonOffset - BUTTON_SIZE / 2, outline.top(),
									 outline.bottom() + 1 - BUTTON_SIZE);

	m_outline.setGeometry(outline);
	setGeometry(buttonX, buttonY, BUTTON_SIZE, BUTTON_SIZE);
	updateHighlight();
}

void OverlayDragHandle::dismiss() {
	m_item        = nullptr;
	m_hoveredItem = nullptr;
	m_dragging    = false;
	m_watchdog.stop();
	m_outline.hide();
	hide();
}

void OverlayDragHandle::updateHighlight() {
	const bool highlighted = m_dragging || geometry().contains(QCursor::pos());
	if (highlighted != m_highlighted) {
		m_highlighted = highlighted;
		update();
	}
	m_outline.setHighlighted(highlighted);
}

void OverlayDragHandle::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);

	const QRectF button = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
	painter.setPen(framePen(m_highlighted));
	painter.setBrush(m_highlighted ? QColor(45, 110, 200, 240) : QColor(25, 25, 25, 220));
	painter.drawRoundedRect(button, 5, 5);

	// Arrows into all four directions
	painter.translate(button.center());
	painter.setPen(QPen(Qt::white, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter.setBrush(Qt::NoBrush);
	for (int i = 0; i < 4; ++i) {
		painter.drawLine(QPointF(0, 0), QPointF(0, -7.5));
		painter.drawPolyline(QPolygonF({ QPointF(-2.5, -5), QPointF(0, -7.5), QPointF(2.5, -5) }));
		painter.rotate(90);
	}
}

void OverlayDragHandle::mousePressEvent(QMouseEvent *event) {
	if (event->button() != Qt::LeftButton || !m_item) {
		return;
	}

	m_dragging      = true;
	m_dragStart     = event->globalPosition();
	m_dragStartRect = m_itemRect;
	updateHighlight();
}

void OverlayDragHandle::mouseMoveEvent(QMouseEvent *event) {
	if (!m_dragging) {
		return;
	}

	const QRectF scene   = sceneRect();
	const QPointF offset = event->globalPosition() - m_dragStart;

	const qreal x = m_dragStartRect.x() + offset.x() * scene.width() / m_gameWindow.width();
	const qreal y = m_dragStartRect.y() + offset.y() * scene.height() / m_gameWindow.height();
	m_itemRect.moveTo(clampToRange(x, 0.0, scene.width() - m_itemRect.width()),
					  clampToRange(y, 0.0, scene.height() - m_itemRect.height()));

	if (m_item == &m_users) {
		m_users.moveTo(m_itemRect.topLeft());
	} else {
		static_cast< OverlayPositionableItem * >(m_item)->moveTo(m_itemRect.topLeft());
	}

	place();
	emit moved();
}

void OverlayDragHandle::mouseReleaseEvent(QMouseEvent *event) {
	if (!m_dragging || event->button() != Qt::LeftButton) {
		return;
	}

	m_dragging = false;
	updateHighlight();

	Global::get().s.save();
}

void OverlayDragHandle::enterEvent(QEnterEvent *) {
	updateHighlight();
}

void OverlayDragHandle::leaveEvent(QEvent *) {
	updateHighlight();
}

void OverlayDragHandle::hideEvent(QHideEvent *event) {
	m_dragging = false;
	QWidget::hideEvent(event);
}
