// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYWINDOW_H_
#define MUMBLE_MUMBLE_OVERLAYWINDOW_H_

#include "OverlayPositionableItem.h"
#include "OverlayUserGroup.h"

#include <QtCore/QRect>
#include <QtCore/QSize>
#include <QtCore/QTimer>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QWidget>

#include <optional>

/// A transparent, click-through window that displays the overlay directly above the window of a game. As this doesn't
/// involve the game itself, it works independently of the graphics API used by it.
class OverlayWindow : public QWidget {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayWindow)

	/// The window (of another application) above which the overlay is shown
	struct Target {
		/// The position and size on the virtual desktop in device-independent pixels
		QRect geometry;
		/// The system's identifier of the window
		quint32 id;
		/// The system's stacking level of the window
		int level;
		bool isApplicationActive;
	};

	// The scene has to outlive the items below
	QGraphicsScene m_scene;
	OverlayUserGroup m_users;
	OverlayPositionableItem m_clock;
	QTimer m_refreshTimer;
	/// The size of the target window in device pixels
	QSize m_sceneSize;
	/// The part of the scene that is covered by this window
	QRectF m_visibleSceneRect;
	bool m_hiddenByUser = false;

	// These functions are implemented by the system-specific backend
	/// @returns The topmost window for which the overlay is not excluded by the settings
	static std::optional< Target > findTarget();
	void placeAbove(const Target &target);

protected:
	void paintEvent(QPaintEvent *event) override;

public:
	OverlayWindow();

	/// Discards all cached graphics, such that changed settings take effect
	void reset();
	void toggleVisibility();

public slots:
	/// Updates the displayed content as well as the position, size and visibility of this window
	void refresh();
};

#endif
