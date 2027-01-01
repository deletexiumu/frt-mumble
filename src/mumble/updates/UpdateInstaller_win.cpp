// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// The Windows client updates as a portable installation: a folder with PORTABLE_FILE that the user can
// write to. install() unpacks the update package into a staging folder inside it and moves the new files
// in place; Windows lets programs and libraries that are in use be renamed, so this works while Mumble
// runs. The replaced files stay in .frtble-update until the next start.
//
// A copy installed by the old MSI (Program Files, not writable) moves to a portable installation in
// %LOCALAPPDATA%\Programs\frtble instead: its files come from the package and the installed ones, shortcuts
// and the mumble:// handler are created for the current user, and after this process has exited the MSI is
// uninstalled, which asks for elevation once.

#include "UpdateInstaller.h"
#include "UpdateManifest.h"
#include "UpdatePackage.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryFile>

#include "win.h"

#include <msi.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace Updates {

namespace {
	/// The upgrade code of the client MSI (installer/ClientInstaller.cs).
	const wchar_t *const CLIENT_UPGRADE_CODE = L"{96585704-941A-49F2-AA7C-E53F9641D7FF}";
	const QString WORK_DIR                   = QStringLiteral(".frtble-update");
	const QString PORTABLE_NAME              = QStringLiteral("frtble");

	enum class Mode { None, Portable, Migrate };

	struct Layout {
		Mode mode = Mode::None;
		QString reason;
		/// The portable installation to update (or create).
		QString target;
	};

	QString knownFolder(REFKNOWNFOLDERID id) {
		PWSTR path = nullptr;
		QString result;
		if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) {
			result = QDir::fromNativeSeparators(QString::fromWCharArray(path));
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

	QString applicationDir() { return QDir::cleanPath(QCoreApplication::applicationDirPath()); }

	/// The product code of the installed client MSI, or an empty string.
	QString installedProductCode() {
		wchar_t productCode[39];
		if (MsiEnumRelatedProductsW(CLIENT_UPGRADE_CODE, 0, 0, productCode) != ERROR_SUCCESS) {
			return QString();
		}
		return QString::fromWCharArray(productCode);
	}

	bool isWritable(const QString &dir) {
		QTemporaryFile probe(dir + QLatin1String("/.frtble-write-test-XXXXXX"));
		return probe.open();
	}


	Layout layout() {
		const QString dir = applicationDir();
		if (QFileInfo::exists(dir + QLatin1Char('/') + PORTABLE_FILE)) {
			if (isWritable(dir)) {
				return { Mode::Portable, QString(), dir };
			}
			return { Mode::None,
					 QCoreApplication::translate("Updates::Installer",
												 "the folder of this portable copy is not writable"),
					 QString() };
		}
		const QString programFiles = QDir::cleanPath(knownFolder(FOLDERID_ProgramFiles));
		if (installedProductCode().isEmpty() || programFiles.isEmpty()
			|| !dir.startsWith(programFiles + QLatin1Char('/'), Qt::CaseInsensitive)) {
			return { Mode::None,
					 QCoreApplication::translate("Updates::Installer",
												 "this copy is neither a portable copy nor the installed one"),
					 QString() };
		}
		const QString programs = knownFolder(FOLDERID_UserProgramFiles);
		if (programs.isEmpty()) {
			return { Mode::None,
					 QCoreApplication::translate("Updates::Installer", "there is no folder for programs of the user"),
					 QString() };
		}
		return { Mode::Migrate, QString(), programs + QLatin1Char('/') + PORTABLE_NAME };
	}

	QString executableIn(const QString &dir) {
		return QDir::toNativeSeparators(dir + QLatin1Char('/')
										+ QFileInfo(QCoreApplication::applicationFilePath()).fileName());
	}

	bool createShortcut(const QString &linkPath, const QString &executable) {
		IShellLinkW *link = nullptr;
		if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
			return false;
		}
		IPersistFile *file = nullptr;
		const bool saved   = SUCCEEDED(link->SetPath(reinterpret_cast< const wchar_t * >(executable.utf16())))
						   && SUCCEEDED(link->SetWorkingDirectory(
							   reinterpret_cast< const wchar_t * >(QFileInfo(executable).absolutePath().utf16())))
						   && SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))
						   && SUCCEEDED(file->Save(
							   reinterpret_cast< const wchar_t * >(QDir::toNativeSeparators(linkPath).utf16()), TRUE));
		if (file) {
			file->Release();
		}
		link->Release();
		return saved;
	}

	bool setRegistryValue(const QString &key, const wchar_t *name, const QString &value) {
		const std::wstring path = key.toStdWString();
		const std::wstring data = value.toStdWString();
		return RegSetKeyValueW(HKEY_CURRENT_USER, path.c_str(), name, REG_SZ, data.c_str(),
							   static_cast< DWORD >((data.size() + 1) * sizeof(wchar_t)))
			   == ERROR_SUCCESS;
	}

	/// What the MSI provided for all users, now for the current user and the portable copy.
	void integrate(const QString &target) {
		const QString executable = executableIn(target);
		const HRESULT com        = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		for (const QString &folder : { knownFolder(FOLDERID_Programs), knownFolder(FOLDERID_Desktop) }) {
			if (folder.isEmpty()
				|| !createShortcut(folder + QLatin1Char('/') + PORTABLE_NAME + QLatin1String(".lnk"), executable)) {
				qWarning("Updater: cannot create a shortcut in %s", qPrintable(folder));
			}
		}
		if (SUCCEEDED(com)) {
			CoUninitialize();
		}

		const QString classes = QStringLiteral("Software\\Classes\\mumble");
		const QString quoted  = QLatin1Char('"') + executable + QLatin1Char('"');
		if (!setRegistryValue(classes, nullptr, QStringLiteral("URL:Mumble"))
			|| !setRegistryValue(classes, L"URL Protocol", QString())
			|| !setRegistryValue(classes + QLatin1String("\\DefaultIcon"), nullptr, quoted)
			|| !setRegistryValue(classes + QLatin1String("\\shell\\open\\command"), nullptr,
								 quoted + QLatin1String(" \"%1\""))) {
			qWarning("Updater: cannot register the mumble: link handler");
		}
		SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
	}

	/// A single-quoted PowerShell string.
	QString quoted(const QString &text) {
		return QLatin1Char('\'') + QString(text).replace(QLatin1Char('\''), QLatin1String("''")) + QLatin1Char('\'');
	}
} // namespace

Capability installCapability() {
	const Layout current = layout();
	return { current.mode != Mode::None, current.reason };
}

const UpdateFile *updateFile(const PlatformRelease &release, const QString &runningVersion, bool full) {
	if (!full) {
		for (const DeltaPackage &delta : release.deltaPackages) {
			if (delta.from == runningVersion) {
				return &delta.file;
			}
		}
	}
	return release.fullPackage ? &*release.fullPackage : nullptr;
}

InstallResult install(const QString &installerPath, const QString &version) {
	const Layout current = layout();
	if (current.mode == Mode::None) {
		return InstallResult{ false, current.reason, QString(), false };
	}
	if (!QDir().mkpath(current.target)) {
		return InstallResult{ false, QStringLiteral("cannot create %1").arg(current.target), QString(), false };
	}
	const QString work = current.target + QLatin1Char('/') + WORK_DIR;
	// Files of an earlier update that a game still had open are removed now, if they can be.
	QDir(work).removeRecursively();
	const QString stamp   = QString::number(QDateTime::currentMSecsSinceEpoch());
	const QString staging = work + QLatin1String("/new-") + stamp;

	const UnpackResult unpacked = unpackPackage(installerPath, version, applicationDir(), current.target, staging);
	if (!unpacked.succeeded) {
		QDir(staging).removeRecursively();
		return InstallResult{ false, unpacked.error, QString(), unpacked.needsFullPackage };
	}
	const SwapResult swapped = swapIn(unpacked, staging, current.target, work + QLatin1String("/old-") + stamp);
	QDir(staging).removeRecursively();
	if (!swapped.succeeded) {
		return InstallResult{ false, swapped.error, QString(), false };
	}
	if (current.mode == Mode::Migrate) {
		integrate(current.target);
	}
	return InstallResult{ true, QString(), work, false };
}

bool afterExit(const QString &installerPath, bool relaunch, QString *error) {
	const Layout current      = layout();
	const QString productCode = current.mode == Mode::Migrate ? installedProductCode() : QString();
	if (current.mode == Mode::None || (!relaunch && productCode.isEmpty())) {
		return true;
	}
	const QString dir    = QFileInfo(installerPath).absolutePath();
	const QString script = QDir(dir).absoluteFilePath(QStringLiteral("after-update.ps1"));
	QStringList lines    = {
        QStringLiteral("$ErrorActionPreference = 'SilentlyContinue'"),
        QStringLiteral("Wait-Process -Id %1 -Timeout 120").arg(QCoreApplication::applicationPid()),
	};
	if (relaunch) {
		lines.append(QStringLiteral("Start-Process -FilePath %1").arg(quoted(executableIn(current.target))));
	}
	if (!productCode.isEmpty()) {
		lines.append(QStringLiteral("Start-Process -FilePath %1 -ArgumentList %2 -Wait")
						 .arg(quoted(systemDirectory() + QLatin1String("\\msiexec.exe")),
							  quoted(QStringLiteral("/x %1 /passive /norestart").arg(productCode))));
	}
	QSaveFile file(script);
	// With a byte order mark, Windows PowerShell reads the script as UTF-8 (paths may contain any character).
	if (!file.open(QIODevice::WriteOnly) || file.write("\xEF\xBB\xBF") != 3
		|| file.write(lines.join(QLatin1String("\r\n")).toUtf8()) < 0 || !file.commit()) {
		if (error) {
			*error = QStringLiteral("cannot write the restart script");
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
			*error = QStringLiteral("cannot start the restart script");
		}
		return false;
	}
	return true;
}

void removeLeftover(const QString &path) {
	// The path comes from the state file: only remove the work folder of an update.
	if (QFileInfo(path).fileName() == WORK_DIR) {
		QDir(path).removeRecursively();
	}
}

} // namespace Updates
