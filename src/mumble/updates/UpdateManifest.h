// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// The signed update manifest and the rules built on it (docs/dev/updates.md). Everything in here is
// free of I/O and UI so that the tests can check it against the fixtures in
// src/tests/TestUpdateManifest.
//
// The scheme is the one of EVE-O Preview (github.com/deletexiumu/eve-o-preview, docs/update-manifest.md):
// - update-manifest.json is an envelope {"format": 1, "payload": base64, "signature": base64}. The signature
//   is an ed25519 signature over SIGNING_PREFIX followed by the raw payload bytes.
// - The payload names, per platform, the newest release that changed that platform and the files to
//   download (size, SHA-256 and mirror URLs in order of preference), plus the release notes.
// - "sequence" grows with every manifest; the client refuses manifests older than the newest one it has
//   accepted, so an old manifest cannot be replayed to keep it on a vulnerable version.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATEMANIFEST_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATEMANIFEST_H_

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QMap>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QUrl>

#include <array>
#include <optional>

namespace Updates {

/// Prefix of the signed message. It keeps manifest signatures apart from SHA256SUMS.txt.sig, which is
/// signed with the same key.
extern const QByteArray SIGNING_PREFIX;
/// The largest manifest the client accepts.
constexpr qsizetype MAX_MANIFEST_BYTES = 1024 * 1024;
/// At most this many skipped releases are listed in the update dialog.
constexpr int MAX_INTERMEDIATE_RELEASES = 10;

/// Platform keys in the manifest and in the release-note markers.
extern const QString PLATFORM_MACOS;
extern const QString PLATFORM_WINDOWS;

/// major.minor.patch. Pre-releases never appear in a manifest, so there is nothing else to compare.
using ReleaseVersion = std::array< int, 3 >;

std::optional< ReleaseVersion > parseVersion(const QString &text);
QString versionToString(const ReleaseVersion &version);

/// A file to download.
struct UpdateFile {
	QString name;
	qint64 size = 0;
	/// Lower-case hex.
	QByteArray sha256;
	/// In order of preference: the CDN first (when there is one), GitHub last.
	QList< QUrl > urls;
};

/// A Windows update package with patches against an older version (docs/dev/updates.md).
struct DeltaPackage {
	QString from;
	UpdateFile file;
};

/// The newest release that changed one platform.
struct PlatformRelease {
	QString version;
	QString tag;
	QUrl pageURL;
	/// The CPU architecture the installer is built for, "arm64" or "x64".
	QString arch;
	/// The installer, then SHA256SUMS.txt and its signature.
	QList< UpdateFile > files;
	/// Windows: the update package with every file, and packages with patches against older versions.
	std::optional< UpdateFile > fullPackage;
	QList< DeltaPackage > deltaPackages;

	/// The installer: the first file.
	const UpdateFile *installer() const { return files.isEmpty() ? nullptr : &files.first(); }
};

/// One release with its notes.
struct ReleaseEntry {
	QString version;
	QStringList platforms;
	/// The Markdown source of docs/release-notes/v<version>.md.
	QString notes;
};

struct Manifest {
	qint64 sequence = 0;
	QMap< QString, PlatformRelease > latest;
	/// Newest first.
	QList< ReleaseEntry > releases;
};

/// Verifies an ed25519 signature. publicKey is the raw 32-byte key.
bool verifyEd25519(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature);

/// Parses a public key given as 64 hex digits. Returns an empty array if the text is not such a key.
QByteArray parsePublicKey(const QString &hex);

/// Opens an envelope: checks the size, the format, the signature and the payload. Returns nothing and sets
/// error (a short English reason for the log) when any of these fails.
std::optional< Manifest > openManifest(const QByteArray &envelope, const QByteArray &publicKey, QString *error);

/// Whether an asset URL taken from a verified manifest may be downloaded. Files are authenticated by their
/// SHA-256, so the source does not have to be trusted; the URL only has to be https without user info.
/// With a test feed, only URLs of the feed's own origin are allowed (and those may be plain http).
bool isAcceptableAssetURL(const QUrl &url, const QUrl &testFeed = QUrl());

/// Whether a release page may be opened in the browser: only release pages of the given repository.
bool isAcceptablePageURL(const QUrl &url, const QString &repository);

/// The release offered to this platform, if it is newer than the running version.
/// skippedVersion is only honored for automatic checks.
std::optional< PlatformRelease > offer(const Manifest &manifest, const QString &platform, const QString &arch,
									   const QString &runningVersion, const QString &skippedVersion, bool manual);

/// The releases between the running version (exclusive) and the offered one (inclusive) that changed the
/// platform, newest first, at most MAX_INTERMEDIATE_RELEASES.
QList< ReleaseEntry > releasesSince(const Manifest &manifest, const QString &platform, const QString &runningVersion,
									const QString &offeredVersion);

/// The notes as shown on one platform: without the platform marker, without the sections whose heading is
/// exactly another platform's name ("macOS", "Windows", any case) and without the heading of this platform's
/// own section (its content stays).
QString notesForPlatform(const QString &notes, const QString &platform);

/// Automatic checks: at most one per CHECK_INTERVAL, and at launch only if the last one is at least
/// MINIMUM_LAUNCH_GAP old. Times are seconds since the epoch; lastCheck 0 means never.
constexpr qint64 CHECK_INTERVAL     = 24 * 3600;
constexpr qint64 MINIMUM_LAUNCH_GAP = 3600;
bool isCheckDue(qint64 lastCheck, qint64 now, bool atLaunch);

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATEMANIFEST_H_
