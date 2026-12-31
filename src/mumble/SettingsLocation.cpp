// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "SettingsLocation.h"

#include "Global.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>

QString SettingsLocation::pointerFilePath() {
	return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
		   + QLatin1String("/settings_location.txt");
}

QString SettingsLocation::defaultPath() {
	return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QLatin1String("/mumble_settings.json");
}

QString SettingsLocation::chosenPath() {
	QFile file(pointerFilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}

	const QString path = QDir::fromNativeSeparators(QString::fromUtf8(file.readAll()).trimmed());
	if (path.isEmpty() || !QDir::isAbsolutePath(path)) {
		return {};
	}

	return QDir::cleanPath(path);
}

bool SettingsLocation::setChosenPath(const QString &path) {
	const QString cleanPath = path.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(path).absoluteFilePath());

	if (cleanPath.isEmpty() || cleanPath == QDir::cleanPath(defaultPath())) {
		return !QFile::exists(pointerFilePath()) || QFile::remove(pointerFilePath());
	}

	QDir().mkpath(QFileInfo(pointerFilePath()).absolutePath());

	QSaveFile file(pointerFilePath());
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	file.write(cleanPath.toUtf8() + '\n');
	return file.commit();
}

bool SettingsLocation::isSettingsFile(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return false;
	}
	return QJsonDocument::fromJson(file.readAll()).isObject();
}

void SettingsLocation::warnNotRemembered(QWidget *parent) {
	QMessageBox::warning(
		parent, tr("Settings location not saved"),
		tr("The chosen location could not be remembered in %1.").arg(QDir::toNativeSeparators(pointerFilePath())));
}

QString SettingsLocation::askForFile(QWidget *parent, bool existing, const QString &startPath) {
	const QString filter = tr("Settings files (*.json)");

	while (true) {
		QString path;
		if (existing) {
			path = QFileDialog::getOpenFileName(parent, tr("Choose a settings file"), startPath, filter);
		} else {
			path = QFileDialog::getSaveFileName(parent, tr("Choose where to save the settings"), startPath, filter,
												nullptr, QFileDialog::DontConfirmOverwrite);
		}

		if (path.isEmpty()) {
			return {};
		}

		if (!path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive)) {
			if (existing) {
				QMessageBox::warning(parent, tr("Not a settings file"), tr("Settings files end with \".json\"."));
				continue;
			}
			path += QLatin1String(".json");
		} else if (!path.endsWith(QLatin1String(".json"))) {
			// Settings::save() only accepts the lowercase extension
			path = path.left(path.size() - 5) + QLatin1String(".json");
		}

		return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
	}
}

bool SettingsLocation::checkExistingFile(QWidget *parent, const QString &path) {
	const QFileInfo info(path);
	if (!info.isWritable()) {
		QMessageBox::warning(parent, tr("Settings file cannot be used"),
							 tr("The file %1 cannot be written. Settings files have to be writable.")
								 .arg(QDir::toNativeSeparators(path)));
		return false;
	}
	if (!isSettingsFile(path)) {
		QMessageBox::warning(parent, tr("Not a settings file"),
							 tr("The file %1 does not contain settings.").arg(QDir::toNativeSeparators(path)));
		return false;
	}
	return true;
}

SettingsLocation::StartupChoice SettingsLocation::askWhenMissing() {
	const QString missingPath = chosenPath();

	QMessageBox box;
	box.setIcon(QMessageBox::Question);
	box.setWindowTitle(tr("Settings file not found"));
	if (missingPath.isEmpty()) {
		box.setText(tr("No settings file was found."));
		box.setInformativeText(
			tr("You can start with new settings, use a settings file from somewhere else, or choose where the new "
			   "settings are saved."));
	} else {
		box.setText(tr("The settings file was not found."));
		box.setInformativeText(tr("The settings are supposed to be in <pre>%1</pre> but this file does not exist or "
								  "cannot be written. If it is on a drive that is not connected, connect it and try "
								  "again.")
								   .arg(QDir::toNativeSeparators(missingPath).toHtmlEscaped()));
	}

	QPushButton *retryButton = nullptr;
	if (!missingPath.isEmpty()) {
		retryButton = box.addButton(tr("Try Again"), QMessageBox::ActionRole);
	}
	QPushButton *openButton = box.addButton(tr("Use Existing File..."), QMessageBox::ActionRole);
	QPushButton *saveButton = box.addButton(tr("Save New Settings As..."), QMessageBox::ActionRole);
	QPushButton *newButton  = box.addButton(tr("Start With New Settings"), QMessageBox::AcceptRole);
	box.setDefaultButton(newButton);
	box.setEscapeButton(newButton);

	const QString startPath = missingPath.isEmpty() ? QDir::homePath() : QFileInfo(missingPath).absolutePath();

	while (true) {
		box.exec();
		QAbstractButton *clicked = box.clickedButton();

		if (retryButton && clicked == retryButton) {
			if (QFileInfo(missingPath).isFile() && QFileInfo(missingPath).isWritable()) {
				return { missingPath, false };
			}
		} else if (clicked == openButton) {
			const QString path = askForFile(nullptr, true, startPath);
			if (!path.isEmpty() && checkExistingFile(nullptr, path)) {
				if (!setChosenPath(path)) {
					qWarning("SettingsLocation: Failed to remember the settings file %s", qUtf8Printable(path));
				}
				return { path, false };
			}
		} else if (clicked == saveButton) {
			const QString path = askForFile(nullptr, false, startPath + QLatin1String("/mumble_settings.json"));
			if (!path.isEmpty()) {
				if (QFileInfo::exists(path)) {
					if (!checkExistingFile(nullptr, path)) {
						continue;
					}
					if (!setChosenPath(path)) {
						qWarning("SettingsLocation: Failed to remember the settings file %s", qUtf8Printable(path));
					}
					return { path, false };
				}
				if (setChosenPath(path)) {
					return { {}, true };
				}
				warnNotRemembered(nullptr);
			}
		} else {
			if (!setChosenPath({})) {
				qWarning("SettingsLocation: Failed to forget the missing settings file");
			}
			return { {}, false };
		}
	}
}

SettingsLocation::Change SettingsLocation::showDialog(QWidget *parent) {
	Settings &settings          = Global::get().s;
	const QString currentPath   = settings.currentLocation();
	const QString nativeCurrent = QDir::toNativeSeparators(currentPath).toHtmlEscaped();

	QMessageBox box(parent);
	box.setIcon(QMessageBox::Information);
	box.setWindowTitle(tr("Settings File"));
	box.setText(tr("The settings are saved in <pre>%1</pre>").arg(nativeCurrent));
	if (settings.settingsLocationFromCommandLine) {
		box.setInformativeText(tr("This file was given on the command line (--config), so it can only be changed "
								  "there."));
	} else {
		box.setInformativeText(tr("You can move them to another folder, for example one that is backed up or synced, "
								  "or use another existing settings file."));
	}

	QPushButton *changeButton = box.addButton(tr("Change Location..."), QMessageBox::ActionRole);
	changeButton->setEnabled(!settings.settingsLocationFromCommandLine);
	QPushButton *showButton = box.addButton(tr("Show in Folder"), QMessageBox::ActionRole);
	box.addButton(QMessageBox::Close);

	while (true) {
		box.exec();
		if (box.clickedButton() == showButton) {
			QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(currentPath).absolutePath()));
			continue;
		}
		if (box.clickedButton() != changeButton) {
			return Change::None;
		}

		const QString path = askForFile(parent, false, currentPath);
		if (path.isEmpty()) {
			continue;
		}
		if (path == QDir::cleanPath(QFileInfo(currentPath).absoluteFilePath())) {
			return Change::None;
		}

		if (QFileInfo::exists(path)) {
			QMessageBox question(parent);
			question.setIcon(QMessageBox::Question);
			question.setWindowTitle(tr("Settings file exists"));
			question.setText(tr("There already is a settings file at <pre>%1</pre>")
								 .arg(QDir::toNativeSeparators(path).toHtmlEscaped()));
			question.setInformativeText(
				tr("Do you want to use the settings in that file, or replace them with the current settings? Replaced "
				   "settings are kept next to it as a backup (%1).")
					.arg(QFileInfo(path).fileName() + QLatin1String(".back")));
			QPushButton *useButton     = question.addButton(tr("Use That File"), QMessageBox::AcceptRole);
			QPushButton *replaceButton = question.addButton(tr("Replace"), QMessageBox::DestructiveRole);
			question.addButton(QMessageBox::Cancel);
			question.setDefaultButton(useButton);
			question.exec();

			if (question.clickedButton() == useButton) {
				if (!checkExistingFile(parent, path)) {
					continue;
				}
				if (!setChosenPath(path)) {
					warnNotRemembered(parent);
					continue;
				}
				// The running client keeps saving to its current file, so that the chosen one is loaded unchanged
				// at the next start.
				return Change::RestartNeeded;
			}
			if (question.clickedButton() != replaceButton) {
				continue;
			}
		}

		const QString oldPath          = settings.settingsLocation;
		const bool oldCreatedBackup    = settings.createdSettingsBackup;
		settings.settingsLocation      = path;
		settings.createdSettingsBackup = false;
		settings.save();

		if (!isSettingsFile(path) || !setChosenPath(path)) {
			settings.settingsLocation      = oldPath;
			settings.createdSettingsBackup = oldCreatedBackup;
			QMessageBox::warning(parent, tr("Settings not moved"),
								 tr("The settings could not be saved in %1. They are still saved in %2.")
									 .arg(QDir::toNativeSeparators(path), QDir::toNativeSeparators(currentPath)));
			continue;
		}

		return Change::Moved;
	}
}
