// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// The platform part of installing an update (docs/dev/updates.md). The file handed in here has already been
// checked against the SHA-256 of the signed manifest.
//
// macOS: the file is an update package (UpdatePackage.h) or, for releases without one, the disk image.
//        install() builds the new app from it and swaps it in place of the running one (see
//        UpdateInstaller_macx.mm). afterExit() reopens the app once this process has exited.
// Windows: the file is an update package (UpdatePackage.h). install() unpacks it and moves the new files into
//          the portable installation, or first creates that installation when Mumble runs from the old MSI
//          installation (see UpdateInstaller_win.cpp). afterExit() starts the new Mumble once this process
//          has exited.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_

#include <QtCore/QString>

namespace Updates {

struct PlatformRelease;
struct UpdateFile;

struct Capability {
	bool canInstall = false;
	/// Why this build can only point to the download page; for the dialog and the log.
	QString reason;
};

/// Whether this build can replace itself.
Capability installCapability();

/// The file to download for a release, or nullptr if it has none for this platform. full: not a delta package,
/// because an earlier one did not fit the installed files.
const UpdateFile *updateFile(const PlatformRelease &release, const QString &runningVersion, bool full);

struct InstallResult {
	bool succeeded = false;
	/// A short English reason for the log.
	QString error;
	/// A directory that has to be removed at the next start (the replaced files).
	QString leftover;
	/// The delta package does not fit the installed files; the full package will.
	bool needsFullPackage = false;
};

/// Installs the update. Blocks; call it off the main thread. version is the version the file must contain.
InstallResult install(const QString &installerPath, const QString &version);

/// Arranges what has to happen after this process has exited. relaunch: start Mumble again afterwards.
bool afterExit(const QString &installerPath, bool relaunch, QString *error);

/// Removes what an earlier install left behind.
void removeLeftover(const QString &path);

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATEINSTALLER_H_
