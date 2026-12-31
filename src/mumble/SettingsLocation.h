// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_SETTINGSLOCATION_H_
#define MUMBLE_MUMBLE_SETTINGSLOCATION_H_

#include <QtCore/QCoreApplication>
#include <QtCore/QString>

class QWidget;

/// Lets the user keep the settings file somewhere else than in the default location.
///
/// The chosen path is remembered in a small text file in the default settings folder, because the settings file
/// itself cannot say where it is.
class SettingsLocation {
	Q_DECLARE_TR_FUNCTIONS(SettingsLocation)

public:
	/// @returns The settings file the user chose, or an empty string if they use the default location.
	static QString chosenPath();
	/// Remembers @p path as the settings file to use from now on. An empty path returns to the default location.
	/// @returns Whether this could be saved
	static bool setChosenPath(const QString &path);

	struct StartupChoice {
		/// The existing settings file to load. Empty to start with new settings.
		QString existingFile;
		/// Whether the new settings have to be written right away, so that the chosen file exists.
		bool saveNow = false;
	};

	/// Asks the user what to do when no settings file was found at startup: start with new settings, use an
	/// existing file or save new settings in a place of their choice.
	static StartupChoice askWhenMissing();

	enum class Change { None, Moved, RestartNeeded };

	/// Shows where the running client saves its settings and lets the user change that.
	/// @returns Moved if the settings are now saved in another file, RestartNeeded if another existing file is used
	/// 	from the next start on
	static Change showDialog(QWidget *parent);

private:
	static QString pointerFilePath();
	static QString defaultPath();
	static bool isSettingsFile(const QString &path);
	/// Asks for a file name until the user gives a usable one or cancels.
	/// @returns The chosen file, or an empty string if the user cancelled
	static QString askForFile(QWidget *parent, bool existing, const QString &startPath);
	/// @returns Whether @p path is a settings file that can be used, after telling the user why not if it is not
	static bool checkExistingFile(QWidget *parent, const QString &path);
	static void warnNotRemembered(QWidget *parent);
};

#endif // MUMBLE_MUMBLE_SETTINGSLOCATION_H_
