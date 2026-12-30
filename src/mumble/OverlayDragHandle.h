// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYDRAGHANDLE_H_
#define MUMBLE_MUMBLE_OVERLAYDRAGHANDLE_H_

#include <QtCore/QElapsedTimer>
#include <QtCore/QList>
#include <QtCore/QRect>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <optional>

class OverlayPositionableItem;
class OverlayUserGroup;
class QGraphicsItem;

/// A small button for moving the parts of the overlay while playing. It appears next to the part on which the cursor
/// rests. Everything else remains click-through, such that the overlay doesn't get in the way of the game.
class OverlayDragHandle : public QWidget {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayDragHandle)

	OverlayUserGroup &m_users;
	const QList< OverlayPositionableItem * > m_texts;

	/// The position and size of the game's window on the virtual desktop in device-independent pixels
	QRect m_gameWindow;
	/// The part of the overlay that can be moved at the moment
	QGraphicsItem *m_item = nullptr;
	/// The area of the scene covered by m_item
	QRectF m_itemRect;
	/// The part of the overlay on which the cursor rests, and since when it does
	QGraphicsItem *m_hoveredItem = nullptr;
	QElapsedTimer m_hoverTimer;

	/// The outline around m_item and the button, relative to this widget
	QRect m_outline;
	QRect m_button;
	/// The vertical center of the button relative to the outline
	int m_buttonOffset = 0;

	/// Dismisses the button if refresh() isn't called anymore, e.g. because the game got stuck
	QTimer m_watchdog;

	bool m_dragging = false;
	QPointF m_dragStart;
	QRectF m_dragStartRect;

	QRectF sceneRect() const;
	/// Maps an area of the scene to the virtual desktop
	QRect toDesktop(const QRectF &rect) const;
	QGraphicsItem *itemAt(const QPoint &desktopPos) const;
	/// Adjusts this widget to the current position of m_item
	void place();
	void dismiss();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void hideEvent(QHideEvent *event) override;

public:
	/// @param users The list of users. Has to outlive this object, just like the texts and their scene.
	/// @param texts The other parts of the overlay, all of which have to be in the same scene
	OverlayDragHandle(OverlayUserGroup &users, const QList< OverlayPositionableItem * > &texts);

	/// Shows, moves or hides the button depending on where the cursor is. Has to be called periodically.
	/// @param gameWindow The window above which the overlay is shown or std::nullopt if it can't be moved currently
	void refresh(const std::optional< QRect > &gameWindow);

signals:
	/// Emitted after a part of the overlay has been moved by the user
	void moved();
};

#endif
