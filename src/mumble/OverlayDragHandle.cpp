// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayDragHandle.h"

#include "OverlayUserGroup.h"
#include "Global.h"

#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QGraphicsScene>

#include <algorithm>
#include <chrono>

/// How long the cursor has to rest on the overlay for the buttons to appear, in milliseconds
static constexpr int HOVER_DELAY = 300;
/// How close to the overlay the cursor has to be. It can be as small as a single number.
static constexpr int HOVER_MARGIN = 4;
/// How far the cursor may leave the outline and the buttons without making them disappear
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

OverlayDragHandle::OverlayDragHandle(OverlayUserGroup &overlay) : QWidget(nullptr, WINDOW_FLAGS), m_overlay(overlay) {
	setWindowAttributes(*this);
	setMouseTracking(true);

	m_watchdog.setSingleShot(true);
	m_watchdog.setInterval(std::chrono::seconds(2));
	connect(&m_watchdog, &QTimer::timeout, this, &OverlayDragHandle::dismiss);
}

QRectF OverlayDragHandle::sceneRect() const {
	return m_overlay.scene()->sceneRect();
}

QRect OverlayDragHandle::toDesktop(const QRectF &rect) const {
	const QRectF scene     = sceneRect();
	const qreal horizontal = m_gameWindow.width() / scene.width();
	const qreal vertical   = m_gameWindow.height() / scene.height();

	return QRectF(rect.x() * horizontal, rect.y() * vertical, rect.width() * horizontal, rect.height() * vertical)
		.toAlignedRect()
		.translated(m_gameWindow.topLeft());
}

bool OverlayDragHandle::isOverlayAt(const QPoint &desktopPos) const {
	const QRectF overlayRect = m_overlay.sceneBoundingRect();
	return !overlayRect.isEmpty()
		   && toDesktop(overlayRect)
				  .adjusted(-HOVER_MARGIN, -HOVER_MARGIN, HOVER_MARGIN, HOVER_MARGIN)
				  .contains(desktopPos);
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

	if (isVisible()) {
		if (!geometry().contains(cursor)) {
			m_isPinned = false;
		}

		const QRect area = geometry() | m_outline.geometry();
		if (area.marginsAdded({ LEAVE_MARGIN, LEAVE_MARGIN, LEAVE_MARGIN, LEAVE_MARGIN }).contains(cursor)) {
			place();
			return;
		}
		dismiss();
	}

	if (!isOverlayAt(cursor)) {
		m_hoverTimer.invalidate();
	} else if (!m_hoverTimer.isValid()) {
		m_hoverTimer.start();
	} else if (m_hoverTimer.hasExpired(HOVER_DELAY)) {
		m_buttonOffset = cursor.y() - toDesktop(m_overlay.sceneBoundingRect()).top();
		place();
		m_outline.show();
		show();
	}
}

void OverlayDragHandle::place() {
	// The overlay can be empty while nobody is talking. Keep the buttons in case the user reaches for them.
	const QRectF overlayRect = m_overlay.sceneBoundingRect();
	if (!m_dragging && !overlayRect.isEmpty()) {
		m_overlayRect = overlayRect;
	}

	const QRect outline = toDesktop(m_overlayRect).adjusted(-2, -2, 2, 2);

	m_outline.setGeometry(outline);

	if (!m_isPinned) {
		// Prefer the left-hand side, where the names of the users begin
		int x = outline.left() - SPACING - BUTTON_SIZE;
		if (x < m_gameWindow.left()) {
			x = outline.right() + 1 + SPACING;
		}
		// The button for moving is the one in the middle, right next to the cursor
		const int height = BUTTON_COUNT * BUTTON_SIZE;
		const int y      = clampToRange(outline.top() + m_buttonOffset - height / 2, m_gameWindow.top(),
                                   m_gameWindow.bottom() + 1 - height);

		setGeometry(x, y, BUTTON_SIZE, height);
	}

	updateHighlight();
}

void OverlayDragHandle::dismiss() {
	m_hoverTimer.invalidate();
	m_dragging = false;
	m_isPinned = false;
	m_watchdog.stop();
	m_outline.hide();
	hide();
}

QRect OverlayDragHandle::buttonRect(Button button) const {
	return QRect(0, static_cast< int >(button) * BUTTON_SIZE, BUTTON_SIZE, BUTTON_SIZE);
}

std::optional< OverlayDragHandle::Button > OverlayDragHandle::buttonAt(const QPoint &pos) const {
	for (Button button : { Button::Enlarge, Button::Move, Button::Shrink }) {
		if (buttonRect(button).contains(pos)) {
			return button;
		}
	}

	return std::nullopt;
}

void OverlayDragHandle::updateHighlight() {
	const std::optional< Button > hovered = m_dragging ? Button::Move : buttonAt(QCursor::pos() - geometry().topLeft());
	if (hovered != m_hoveredButton) {
		m_hoveredButton = hovered;
		setCursor(hovered == Button::Move ? Qt::SizeAllCursor : Qt::PointingHandCursor);
		update();
	}
	m_outline.setHighlighted(hovered.has_value());
}

void OverlayDragHandle::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);

	QPainterPath shape;
	shape.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
	painter.fillPath(shape, QColor(25, 25, 25, 220));

	if (m_hoveredButton) {
		painter.save();
		painter.setClipRect(buttonRect(*m_hoveredButton));
		painter.fillPath(shape, QColor(45, 110, 200, 240));
		painter.restore();
	}

	painter.setPen(framePen(m_hoveredButton.has_value()));
	painter.drawPath(shape);

	for (Button button : { Button::Enlarge, Button::Move, Button::Shrink }) {
		painter.save();
		painter.translate(QRectF(buttonRect(button)).center());
		paintIcon(painter, button);
		painter.restore();
	}
}

void OverlayDragHandle::paintIcon(QPainter &painter, Button button) const {
	const bool isEnabled = button == Button::Move || m_overlay.canResize(button == Button::Enlarge);
	painter.setPen(QPen(QColor(255, 255, 255, isEnabled ? 255 : 90), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter.setBrush(Qt::NoBrush);

	if (button != Button::Move) {
		painter.drawLine(QPointF(-5, 0), QPointF(5, 0));
		if (button == Button::Enlarge) {
			painter.drawLine(QPointF(0, -5), QPointF(0, 5));
		}
		return;
	}

	// Arrows into all four directions
	for (int i = 0; i < 4; ++i) {
		painter.drawLine(QPointF(0, 0), QPointF(0, -7.5));
		painter.drawPolyline(QPolygonF({ QPointF(-2.5, -5), QPointF(0, -7.5), QPointF(2.5, -5) }));
		painter.rotate(90);
	}
}

void OverlayDragHandle::mousePressEvent(QMouseEvent *event) {
	if (event->button() != Qt::LeftButton) {
		return;
	}

	const std::optional< Button > button = buttonAt(event->position().toPoint());
	if (!button) {
		return;
	}

	if (*button != Button::Move) {
		m_overlay.resize(*button == Button::Enlarge);
		m_isPinned = true;
		place();
		update();
		emit changed();

		Global::get().s.save();
		return;
	}

	m_isPinned      = false;
	m_dragging      = true;
	m_dragStart     = event->globalPosition();
	m_dragStartRect = m_overlayRect;
	updateHighlight();
}

void OverlayDragHandle::mouseMoveEvent(QMouseEvent *event) {
	if (!m_dragging) {
		updateHighlight();
		return;
	}

	const QRectF scene   = sceneRect();
	const QPointF offset = event->globalPosition() - m_dragStart;

	const qreal x = m_dragStartRect.x() + offset.x() * scene.width() / m_gameWindow.width();
	const qreal y = m_dragStartRect.y() + offset.y() * scene.height() / m_gameWindow.height();
	m_overlayRect.moveTo(clampToRange(x, 0.0, scene.width() - m_overlayRect.width()),
						 clampToRange(y, 0.0, scene.height() - m_overlayRect.height()));

	m_overlay.moveTo(m_overlayRect.topLeft());

	place();
	emit changed();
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
