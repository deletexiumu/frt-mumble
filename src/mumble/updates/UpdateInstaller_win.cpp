// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// The installer (the WiX bundle, mumble_client-<version>-x64.exe) upgrades the installed MSI in place and
// asks for elevation itself. It cannot replace files that are in use, so a PowerShell script waits for this
// process to exit, runs the installer with /passive and, if asked to and the installer succeeded, starts
// Mumble again without elevation.

#include "UpdateInstaller.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QSaveFile>

#include "win.h"

#include <msi.h>
#include <shlobj.h>

namespace Updates {

namespace {
	/// The upgrade code of the client MSI (installer/ClientInstaller.cs).
	const wchar_t *const CLIENT_UPGRADE_CODE = L"{D269FC55-4F2C-4285-9AA9-4D034AF305C4}";

	QString programFiles() {
		PWSTR path = nullptr;
		QString result;
		if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path))) {
			result = QString::fromWCharArray(path);
		}
		CoTaskMemFree(path);
		return result;
	}

	QString systemDirectory() {
		wchar_t buffer[MAX_PATH];
		const UINT length = GetSystemDirectoryW(buffer, MAX_PATH);
		return length > 0 && length < MAX_PATH ? QString::fromWCharArray(buffer, static_cast< int >(length))
											   : QString();
	}

	/// A single-quoted PowerShell string.
	QString quoted(const QString &text) {
		return QLatin1Char('\'') + QString(text).replace(QLatin1Char('\''), QLatin1String("''")) + QLatin1Char('\'');
	}
} // namespace

Capability installCapability() {
	wchar_t productCode[39];
	if (MsiEnumRelatedProductsW(CLIENT_UPGRADE_CODE, 0, 0, productCode) != ERROR_SUCCESS) {
		return { false,
				 QCoreApplication::translate("Updates::Installer", "Mumble was not installed with its installer") };
	}
	const QString root = QDir::cleanPath(programFiles());
	const QString dir  = QDir::cleanPath(QDir::toNativeSeparators(QCoreApplication::applicationDirPath()));
	if (root.isEmpty()
		|| !QDir::toNativeSeparators(dir).startsWith(QDir::toNativeSeparators(root) + QLatin1Char('\\'),
													 Qt::CaseInsensitive)) {
		return { false, QCoreApplication::translate("Updates::Installer",
													"this copy does not run from the installation folder") };
	}
	return { true, QString() };
}

InstallResult install(const QString &installerPath, const QString &) {
	if (!QFileInfo(installerPath).isFile()) {
		return InstallResult{ false, QStringLiteral("the installer is missing"), QString() };
	}
	return InstallResult{ true, QString(), QString() };
}

bool afterExit(const QString &installerPath, bool relaunch, QString *error) {
	const QString dir       = QFileInfo(installerPath).absolutePath();
	const QString script    = QDir(dir).absoluteFilePath(QStringLiteral("install-update.ps1"));
	const QStringList lines = {
		QStringLiteral("$ErrorActionPreference = 'SilentlyContinue'"),
		QStringLiteral("Wait-Process -Id %1 -Timeout 120").arg(QCoreApplication::applicationPid()),
		QStringLiteral("$installer = Start-Process -FilePath %1 -ArgumentList %2 -Wait -PassThru")
			.arg(quoted(QDir::toNativeSeparators(installerPath)),
				 quoted(QStringLiteral("/passive /norestart /log \"%1\"")
							.arg(QDir::toNativeSeparators(QDir(dir).absoluteFilePath(QStringLiteral("install.log")))))),
		QStringLiteral("if ($%1 -and ($installer.ExitCode -eq 0 -or $installer.ExitCode -eq 3010)) {")
			.arg(relaunch ? QStringLiteral("true") : QStringLiteral("false")),
		QStringLiteral("    Start-Process -FilePath %1")
			.arg(quoted(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()))),
		QStringLiteral("}"),
	};
	QSaveFile file(script);
	// With a byte order mark, Windows PowerShell reads the script as UTF-8 (paths may contain any character).
	if (!file.open(QIODevice::WriteOnly) || file.write("\xEF\xBB\xBF") != 3
		|| file.write(lines.join(QLatin1String("\r\n")).toUtf8()) < 0 || !file.commit()) {
		if (error) {
			*error = QStringLiteral("cannot write the install script");
		}
		return false;
	}

	QProcess process;
	process.setProgram(systemDirectory() + QLatin1String("\\WindowsPowerShell\\v1.0\\powershell.exe"));
	process.setArguments({ QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
						   QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"),
						   QDir::toNativeSeparators(script) });
	process.setCreateProcessArgumentsModifier(
		[](QProcess::CreateProcessArguments *arguments) { arguments->flags |= CREATE_NO_WINDOW; });
	if (!process.startDetached()) {
		if (error) {
			*error = QStringLiteral("cannot start the installer");
		}
		return false;
	}
	return true;
}

void removeLeftover(const QString &) {
}

} // namespace Updates
