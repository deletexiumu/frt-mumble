// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYEXCLUSION_H_
#define MUMBLE_MUMBLE_OVERLAYEXCLUSION_H_

#include <QtCore/QString>
#include <QtCore/QStringList>

struct OverlaySettings;

/// A running application on top of which the overlay may be shown
struct OverlayApplication {
	/// The identifier that is used for this application in the exclusion lists of OverlaySettings
	QString identifier;
	QString path;
	/// The identifiers of the applications this application was (indirectly) started by
	QStringList ancestors;
	bool isGame = false;
};

/// @returns Whether the overlay shall be shown on top of the given application. The rules are the same ones that the
/// overlay library applies on Windows (see overlay/excludecheck.cpp).
bool isOverlayAllowed(const OverlaySettings &settings, const OverlayApplication &application);

#endif
