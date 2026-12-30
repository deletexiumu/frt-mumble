// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYFRAMERATE_H_
#define MUMBLE_MUMBLE_OVERLAYFRAMERATE_H_

#include <QtCore/QtGlobal>

#include <memory>
#include <optional>

/// Measures how many times per second the window of another application is redrawn
class OverlayFrameRate {
private:
	Q_DISABLE_COPY(OverlayFrameRate)

	struct Private;
	std::unique_ptr< Private > d;

public:
	OverlayFrameRate();
	~OverlayFrameRate();

	/// @returns Whether the system allows measuring, which requires the permission to record the screen
	static bool isPermitted();
	/// Makes the system ask the user for the permission, unless they have already been asked before
	static void requestPermission();

	/// Has to be called periodically, as this is what updates the result as well
	/// @param window The system's identifier of the window
	/// @returns The frame rate or std::nullopt if it isn't known (yet)
	std::optional< int > measure(quint32 window);
	void stop();
};

#endif
