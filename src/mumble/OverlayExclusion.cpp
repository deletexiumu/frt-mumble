// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayExclusion.h"

#include "Settings.h"

#include <algorithm>

static bool isInDirectory(const QString &path, QString directory) {
	if (!directory.endsWith(QLatin1Char('/'))) {
		directory += QLatin1Char('/');
	}

	return path.startsWith(directory, Qt::CaseInsensitive);
}

bool isOverlayAllowed(const OverlaySettings &settings, const OverlayApplication &application) {
	const bool isWhitelisted = settings.qslWhitelist.contains(application.identifier, Qt::CaseInsensitive);
	// Launchers are not supposed to show the overlay themselves
	const bool isBlacklisted = settings.qslBlacklist.contains(application.identifier, Qt::CaseInsensitive)
							   || settings.qslLaunchers.contains(application.identifier, Qt::CaseInsensitive);

	switch (settings.oemOverlayExcludeMode) {
		case OverlaySettings::WhitelistExclusionMode:
			return isWhitelisted;
		case OverlaySettings::BlacklistExclusionMode:
			return !isBlacklisted;
		case OverlaySettings::LauncherFilterExclusionMode:
			break;
	}

	if (isBlacklisted) {
		return false;
	}

	const bool isInAllowedPath =
		std::any_of(settings.qslPaths.begin(), settings.qslPaths.end(),
					[&](const QString &directory) { return isInDirectory(application.path, directory); });
	const bool hasAllowedLauncher =
		std::any_of(application.ancestors.begin(), application.ancestors.end(), [&](const QString &ancestor) {
			return settings.qslLaunchers.contains(ancestor, Qt::CaseInsensitive);
		});

	return application.isGame || isWhitelisted || isInAllowedPath || hasAllowedLauncher;
}
