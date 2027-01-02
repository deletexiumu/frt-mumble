// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// Update packages of the portable Windows client and of the macOS app (docs/dev/updates.md,
// scripts/build_update_package.py). Free of platform code so that src/tests/TestUpdatePackage can run it
// everywhere.
//
// A package is "FRTPKG01", a little-endian uint32 header length, the JSON header and then, for every file
// whose data is "full" or "patch", its blocks: a little-endian uint32 length and that many bytes in the
// format of qCompress(). The blocks of a full file are its content; the blocks of a patch hold bsdiff
// records (little-endian int64 x, y, z, then x bytes to add to the old file and y new bytes). A "same" file
// is unchanged since the package's base version. Format 2 (macOS, paths relative to the app bundle) adds
// "executable" to files and lists every directory in "dirs".
//
// The package itself has been checked against the SHA-256 of the signed manifest before it gets here.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATEPACKAGE_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATEPACKAGE_H_

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace Updates {

/// Lists the files of a portable installation, in its directory.
extern const QString PORTABLE_FILE;

struct PackageFile {
	enum class Data { Full, Patch, Same };

	/// Relative, with '/'.
	QString path;
	qint64 size = 0;
	/// Lower-case hex.
	QByteArray sha256;
	Data data = Data::Full;
	/// Patch only: the file the patch applies to.
	QByteArray baseSha256;
	int blocks = 0;
	/// Format 2: the file gets mode 0755 instead of 0644.
	bool executable = false;
};

struct PackageHeader {
	QString version;
	/// The version the patches apply to; empty for a full package.
	QString base;
	QList< PackageFile > files;
	/// Format 2: every directory, created even when empty.
	QStringList dirs;
	/// Format 2: files get the modes of the package.
	bool hasModes = false;
};

/// Whether a relative path may name a file of the client: parts of letters, digits, '.', '_' and '-' that
/// do not start with '.' or '-' and do not end with '.'.
bool isAcceptablePackagePath(const QString &path);

/// SHA-256 of a file as lower-case hex, or an empty array if it cannot be read.
QByteArray sha256OfFile(const QString &path);

struct UnpackResult {
	bool succeeded = false;
	/// A short English reason for the log.
	QString error;
	/// A file that the package does not contain is not the one of its base version: a full package is needed.
	bool needsFullPackage = false;
	PackageHeader header;
	/// The files written to the staging directory, relative paths.
	QStringList staged;
};

/// Writes every file of the package that targetDir does not have yet into stagingDir (which must be empty);
/// with an empty targetDir, all of them (macOS builds the whole new app). Patches apply to, and unchanged
/// files are copied from, the files in baseDir. version is the version the package must contain.
UnpackResult unpackPackage(const QString &packagePath, const QString &version, const QString &baseDir,
						   const QString &targetDir, const QString &stagingDir);

struct SwapResult {
	bool succeeded = false;
	QString error;
};

/// Moves the staged files into targetDir. The files they replace, and the files that targetDir's
/// PORTABLE_FILE lists but the package does not, go to backupDir (on the same volume); running programs
/// may keep them open. Then writes the package's file list to PORTABLE_FILE. Moves everything back if a step
/// fails.
SwapResult swapIn(const UnpackResult &unpacked, const QString &stagingDir, const QString &targetDir,
				  const QString &backupDir);

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATEPACKAGE_H_
