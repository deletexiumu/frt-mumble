// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYDRAGHANDLE_H_
#define MUMBLE_MUMBLE_OVERLAYDRAGHANDLE_H_

#include <QtCore/QElapsedTimer>
#include <QtCore/QRect>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <optional>

class OverlayUserGroup;
class QPainter;

/// A frame around the overlay while it can be moved. It's a window of its own because clicks have to go through
/// it.
class OverlayDragOutline : public QWidget {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayDragOutline)

	bool m_highlighted = false;

protected:
	void paintEvent(QPaintEvent *event) override;

public:
	OverlayDragOutline();

	void setHighlighted(bool highlighted);
};

/// Small buttons for moving and resizing the overlay while playing. They appear when the cursor rests on the overlay.
/// Everything else remains click-through, such that the overlay doesn't get in the way of the game.
class OverlayDragHandle : public QWidget {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayDragHandle)

	/// From top to bottom
	enum class Button { Enlarge, Move, Shrink };
	static constexpr int BUTTON_COUNT = 3;

	OverlayUserGroup &m_overlay;

	/// The position and size of the game's window on the virtual desktop in device-independent pixels
	QRect m_gameWindow;
	/// The area of the scene covered by the overlay
	QRectF m_overlayRect;
	/// Measures for how long the cursor has been resting on the overlay. Invalid while it's elsewhere.
	QElapsedTimer m_hoverTimer;

	OverlayDragOutline m_outline;
	/// The button below the cursor
	std::optional< Button > m_hoveredButton;
	/// The vertical center of the buttons relative to the outline
	int m_buttonOffset = 0;
	/// Whether the buttons stay where they are, although the overlay has a different size now. Otherwise, they could
	/// move away from the cursor between two clicks.
	bool m_isPinned = false;

	/// Dismisses the buttons if refresh() isn't called anymore, e.g. because the game got stuck
	QTimer m_watchdog;

	bool m_dragging = false;
	QPointF m_dragStart;
	QRectF m_dragStartRect;

	QRectF sceneRect() const;
	/// Maps an area of the scene to the virtual desktop
	QRect toDesktop(const QRectF &rect) const;
	bool isOverlayAt(const QPoint &desktopPos) const;
	std::optional< Button > buttonAt(const QPoint &pos) const;
	QRect buttonRect(Button button) const;
	void paintIcon(QPainter &painter, Button button) const;
	/// Adjusts the buttons and the outline to the current position of the overlay
	void place();
	void dismiss();
	void updateHighlight();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void enterEvent(QEnterEvent *event) override;
	void leaveEvent(QEvent *event) override;
	void hideEvent(QHideEvent *event) override;

public:
	/// @param overlay Has to outlive this object, just like its scene
	explicit OverlayDragHandle(OverlayUserGroup &overlay);

	/// Shows, moves or hides the buttons depending on where the cursor is. Has to be called periodically.
	/// @param gameWindow The window above which the overlay is shown or std::nullopt if it can't be moved currently
	void refresh(const std::optional< QRect > &gameWindow);

	/// @returns The frame that is visible together with the buttons
	OverlayDragOutline &outline() { return m_outline; }

signals:
	/// Emitted after the overlay has been moved or resized by the user
	void changed();
};

#endif
