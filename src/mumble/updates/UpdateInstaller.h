// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// The platform part of installing an update (docs/dev/updates.md). The installer file handed in here has
// already been checked against the SHA-256 of the signed manifest.
//
// macOS: install() swaps the downloaded Mumble.app in place of the running one (see UpdateInstaller_macx.mm).
//        afterExit() reopens the app once this process has exited.
// Windows: install() only checks the file again; the installer cannot replace files that are in use, so
//          afterExit() starts it (and reopens Mumble when it succeeded) once this process has exited.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_

#include <QtCore/QString>

namespace Updates {

struct Capability {
	bool canInstall = false;
	/// Why this build can only point to the download page; for the dialog and the log.
	QString reason;
};

/// Whether this build can replace itself.
Capability installCapability();

struct InstallResult {
	bool succeeded = false;
	/// A short English reason for the log.
	QString error;
	/// A directory that has to be removed at the next start (macOS: the replaced app).
	QString leftover;
};

/// Installs the update. Blocks; call it off the main thread. version is the version the installer must
/// contain.
InstallResult install(const QString &installerPath, const QString &version);

/// Arranges what has to happen after this process has exited. relaunch: start Mumble again afterwards.
bool afterExit(const QString &installerPath, bool relaunch, QString *error);

/// Removes what an earlier install left behind.
void removeLeftover(const QString &path);

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_
