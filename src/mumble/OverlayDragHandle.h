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

/// A small button for moving the overlay while playing. It appears when the cursor rests on the overlay. Everything
/// else remains click-through, such that the overlay doesn't get in the way of the game.
class OverlayDragHandle : public QWidget {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayDragHandle)

	OverlayUserGroup &m_overlay;

	/// The position and size of the game's window on the virtual desktop in device-independent pixels
	QRect m_gameWindow;
	/// The area of the scene covered by the overlay
	QRectF m_overlayRect;
	/// Measures for how long the cursor has been resting on the overlay. Invalid while it's elsewhere.
	QElapsedTimer m_hoverTimer;

	OverlayDragOutline m_outline;
	bool m_highlighted = false;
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
	bool isOverlayAt(const QPoint &desktopPos) const;
	/// Adjusts the button and the outline to the current position of the overlay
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

	/// Shows, moves or hides the button depending on where the cursor is. Has to be called periodically.
	/// @param gameWindow The window above which the overlay is shown or std::nullopt if it can't be moved currently
	void refresh(const std::optional< QRect > &gameWindow);

	/// @returns The frame that is visible together with this button
	OverlayDragOutline &outline() { return m_outline; }

signals:
	/// Emitted after the overlay has been moved by the user
	void moved();
};

#endif
