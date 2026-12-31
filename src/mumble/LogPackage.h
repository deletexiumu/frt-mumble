// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LOGPACKAGE_H_
#define MUMBLE_MUMBLE_LOGPACKAGE_H_

#include <QtCore/QString>
#include <QtCore/QStringList>

/// Puts everything that helps to find the cause of a problem into one zip file: the debug and regular logs, the
/// system information, the settings without secrets and, on macOS, the crash reports of this program.
namespace LogPackage {

struct Options {
	/// What the user wrote about the problem
	QString description;
	/// Replaces server names and IPv4 addresses, for packages that are going to be public
	bool hideServers = true;
};

/// Where a package is saved by default: a new file name on the desktop.
QString defaultPath();

/// Writes the package to @p path. On failure, returns false and sets @p error.
bool create(const QString &path, const Options &options, QString &error);

/// Replaces API keys, tokens and the given passwords in log text.
QString scrubSecrets(QString text, const QStringList &passwords);
/// Replaces the given server names and all IPv4 addresses.
QString hideServers(QString text, const QStringList &hosts);

} // namespace LogPackage

#endif // MUMBLE_MUMBLE_LOGPACKAGE_H_
