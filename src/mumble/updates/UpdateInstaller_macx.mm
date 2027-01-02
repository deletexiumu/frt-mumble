// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// Replacing the running app with a new one, built from the downloaded update package or copied from the
// downloaded disk image. Nothing touches the installed app before step 7, and every failure after it puts the
// old app back:
// 1. and 2. Update package (UpdatePackage.h): unpack it into a staging directory on the volume of the
//    installed app. Patches apply to, and unchanged files are copied from, the installed app; every file is
//    checked against the SHA-256 in the package. If the installed app is not the one the patches were made
//    for, the full package is needed.
//    Disk image: mount it read-only below the cache directory, copy the app from it into the staging
//    directory, then unmount.
// 3. The copy must be validly signed and satisfy the designated requirement of the running app, so only
//    builds signed with the same certificate can replace it.
// 4. Its bundle identifier must be the running app's and its version the expected one.
// 5. Remove the quarantine attribute.
// 6. The installed path must still be a real directory with the running app's bundle identifier.
// 7. Swap copy and installed app atomically (renamex_np with RENAME_SWAP, APFS only).
// 8. Check the signature at the installed path again; swap back if that fails.
// 9. Register the new app with Launch Services. The old app stays in the staging directory, which the next
//    start removes (this process still has files of it open).

#include "UpdateInstaller.h"
#include "UpdateManifest.h"
#include "UpdatePackage.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>

#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Updates {

namespace {
	QString toQString(NSString *string) { return string ? QString::fromNSString(string) : QString(); }

	NSURL *installedURL() { return [[NSBundle mainBundle] bundleURL]; }

	bool isRealDirectory(const QString &path) {
		struct stat info;
		return lstat(path.toUtf8().constData(), &info) == 0 && S_ISDIR(info.st_mode);
	}

	bool run(const QString &program, const QStringList &arguments, int timeoutMs = 120 * 1000) {
		QProcess process;
		process.start(program, arguments);
		if (!process.waitForFinished(timeoutMs)) {
			process.kill();
			process.waitForFinished();
			return false;
		}
		return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
	}

	/// The designated requirement of the running app, or null.
	SecRequirementRef copyOwnRequirement() {
		SecCodeRef code = nullptr;
		if (SecCodeCopySelf(kSecCSDefaultFlags, &code) != errSecSuccess) {
			return nullptr;
		}
		SecRequirementRef requirement = nullptr;
		OSStatus status               = SecCodeCopyDesignatedRequirement(code, kSecCSDefaultFlags, &requirement);
		CFRelease(code);
		return status == errSecSuccess ? requirement : nullptr;
	}

	/// 0 if the bundle at path is validly signed and satisfies the running app's designated requirement.
	OSStatus checkSignature(const QString &path) {
		SecRequirementRef requirement = copyOwnRequirement();
		if (!requirement) {
			return errSecCSReqFailed;
		}
		SecStaticCodeRef code = nullptr;
		NSURL *url            = [NSURL fileURLWithPath:path.toNSString() isDirectory:YES];
		OSStatus status       = SecStaticCodeCreateWithPath((__bridge CFURLRef) url, kSecCSDefaultFlags, &code);
		if (status == errSecSuccess) {
			status = SecStaticCodeCheckValidityWithErrors(
				code, kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSCheckNestedCode, requirement,
				nullptr);
			CFRelease(code);
		}
		CFRelease(requirement);
		return status;
	}

	QString bundleValue(const QString &bundlePath, NSString *key) {
		NSBundle *bundle = [NSBundle bundleWithPath:bundlePath.toNSString()];
		id value         = [bundle objectForInfoDictionaryKey:key];
		return [value isKindOfClass:[NSString class]] ? toQString(value) : QString();
	}

	InstallResult failure(const QString &error) { return InstallResult{ false, error, QString(), false }; }

	/// Unmounts the disk image when it goes out of scope.
	struct Mount {
		QString point;
		void detach() {
			if (!point.isEmpty()) {
				run(QStringLiteral("/usr/bin/hdiutil"), { QStringLiteral("detach"), point, QStringLiteral("-force") });
				QDir().rmdir(point);
				point.clear();
			}
		}
		~Mount() { detach(); }
	};
} // namespace

Capability installCapability() {
	const QString bundlePath = toQString(installedURL().path);
	if (!bundlePath.endsWith(QLatin1String(".app"))) {
		return { false, QCoreApplication::translate("Updates::Installer", "not running from an app bundle") };
	}
	if (bundlePath.contains(QLatin1String("/AppTranslocation/"))) {
		return { false, QCoreApplication::translate("Updates::Installer", "running from a translocated copy; move Mumble to Applications") };
	}

	SecCodeRef code = nullptr;
	if (SecCodeCopySelf(kSecCSDefaultFlags, &code) != errSecSuccess) {
		return { false, QCoreApplication::translate("Updates::Installer", "cannot read the code signature") };
	}
	CFDictionaryRef info = nullptr;
	OSStatus status = SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info);
	CFRelease(code);
	if (status != errSecSuccess || !info) {
		return { false, QCoreApplication::translate("Updates::Installer", "cannot read the code signature") };
	}
	NSDictionary *dictionary = (__bridge NSDictionary *) info;
	const uint32_t flags     = [dictionary[(__bridge NSString *) kSecCodeInfoFlags] unsignedIntValue];
	const bool signedWithCertificate = dictionary[(__bridge NSString *) kSecCodeInfoCertificates] != nil;
	CFRelease(info);
	if ((flags & kSecCodeSignatureAdhoc) || !signedWithCertificate) {
		return { false, QCoreApplication::translate("Updates::Installer", "this build is not signed with a certificate") };
	}
	SecRequirementRef requirement = copyOwnRequirement();
	if (!requirement) {
		return { false, QCoreApplication::translate("Updates::Installer", "this build has no designated requirement") };
	}
	CFRelease(requirement);

	const QString parent = QFileInfo(bundlePath).absolutePath();
	if (access(parent.toUtf8().constData(), W_OK) != 0 || access(bundlePath.toUtf8().constData(), W_OK) != 0) {
		return { false, QCoreApplication::translate("Updates::Installer", "no permission to replace %1").arg(bundlePath) };
	}
	NSNumber *swap = nil;
	[installedURL() getResourceValue:&swap forKey:NSURLVolumeSupportsSwapRenamingKey error:nil];
	if (swap && !swap.boolValue) {
		return { false, QCoreApplication::translate("Updates::Installer", "the volume of %1 does not support atomic replacement").arg(bundlePath) };
	}
	return { true, QString() };
}

const UpdateFile *updateFile(const PlatformRelease &release, const QString &runningVersion, bool full) {
	if (!full) {
		for (const DeltaPackage &delta : release.deltaPackages) {
			if (delta.from == runningVersion) {
				return &delta.file;
			}
		}
	}
	// Releases before 1.10 have only the disk image.
	return release.fullPackage ? &*release.fullPackage : release.installer();
}

InstallResult install(const QString &installerPath, const QString &version) {
	@autoreleasepool {
		const Capability capability = installCapability();
		if (!capability.canInstall) {
			return failure(capability.reason);
		}
		NSURL *installed            = installedURL();
		const QString installedPath = toQString(installed.path);
		const QString bundleId      = toQString([[NSBundle mainBundle] bundleIdentifier]);

		// The staging directory.
		NSError *error    = nil;
		NSURL *stagingURL = [[NSFileManager defaultManager] URLForDirectory:NSItemReplacementDirectory
																   inDomain:NSUserDomainMask
														  appropriateForURL:installed
																	 create:YES
																	  error:&error];
		if (!stagingURL) {
			return failure(QStringLiteral("cannot create a staging directory: %1")
							   .arg(toQString(error.localizedDescription)));
		}
		const QString staging = toQString(stagingURL.path);
		chmod(staging.toUtf8().constData(), 0700);
		auto discardStaging = [&staging]() { QDir(staging).removeRecursively(); };
		QString staged;

		if (installerPath.endsWith(QLatin1String(".frtpkg"))) {
			// 1. and 2. Unpack the update package.
			staged = staging + QLatin1Char('/') + QFileInfo(installedPath).fileName();
			const UnpackResult unpacked = unpackPackage(installerPath, version, installedPath, QString(), staged);
			if (!unpacked.succeeded) {
				discardStaging();
				return InstallResult{ false, unpacked.error, QString(), unpacked.needsFullPackage };
			}
		} else {
			// 1. Mount.
			Mount mount;
			const QString mountPoint = QFileInfo(installerPath).absolutePath() + QLatin1String("/mnt");
			run(QStringLiteral("/usr/bin/hdiutil"), { QStringLiteral("detach"), mountPoint, QStringLiteral("-force") });
			QDir(mountPoint).removeRecursively();
			if (!QDir().mkpath(mountPoint)
				|| !run(QStringLiteral("/usr/bin/hdiutil"),
						{ QStringLiteral("attach"), QStringLiteral("-nobrowse"), QStringLiteral("-readonly"),
						  QStringLiteral("-noautoopen"), QStringLiteral("-mountpoint"), mountPoint, installerPath })) {
				QDir().rmdir(mountPoint);
				discardStaging();
				return failure(QStringLiteral("cannot mount the disk image"));
			}
			mount.point = mountPoint;
			// Its name may have changed. The installed app keeps the name it has.
			const QStringList apps =
				QDir(mountPoint).entryList({ QStringLiteral("*.app") }, QDir::Dirs | QDir::NoSymLinks);
			if (apps.size() != 1 || !isRealDirectory(mountPoint + QLatin1Char('/') + apps.first())) {
				discardStaging();
				return failure(QStringLiteral("the disk image does not contain exactly one app"));
			}
			const QString source = mountPoint + QLatin1Char('/') + apps.first();

			// 2. Copy into the staging directory, then unmount.
			staged = staging + QLatin1Char('/') + apps.first();
			if (!run(QStringLiteral("/usr/bin/ditto"), { source, staged })) {
				discardStaging();
				return failure(QStringLiteral("cannot copy the app from the disk image"));
			}
			mount.detach();
		}

		// 3. and 4.
		if (OSStatus status = checkSignature(staged); status != errSecSuccess) {
			discardStaging();
			return failure(status == errSecCSReqFailed
							   ? QStringLiteral("the new version is signed by someone else")
							   : QStringLiteral("the new version has an invalid signature (%1)").arg(status));
		}
		if (bundleValue(staged, @"CFBundleIdentifier") != bundleId
			|| bundleValue(staged, @"CFBundleVersion") != version) {
			discardStaging();
			return failure(QStringLiteral("the update contains another app or version"));
		}

		// 5.
		run(QStringLiteral("/usr/bin/xattr"), { QStringLiteral("-dr"), QStringLiteral("com.apple.quarantine"), staged });

		// 6. and 7.
		if (!isRealDirectory(installedPath) || bundleValue(installedPath, @"CFBundleIdentifier") != bundleId) {
			discardStaging();
			return failure(QStringLiteral("the installed app changed"));
		}
		if (renamex_np(staged.toUtf8().constData(), installedPath.toUtf8().constData(), RENAME_SWAP) != 0) {
			const int code = errno;
			discardStaging();
			return failure(QStringLiteral("cannot replace the installed app (errno %1)").arg(code));
		}

		// 8.
		if (checkSignature(installedPath) != errSecSuccess) {
			if (renamex_np(staged.toUtf8().constData(), installedPath.toUtf8().constData(), RENAME_SWAP) == 0) {
				discardStaging();
				return failure(QStringLiteral("the installed copy failed the signature check; the old version is back"));
			}
			qCritical("Updater: the update failed its signature check and the old version could not be put back; "
					  "it is in %s",
					  qPrintable(staging));
			return failure(QStringLiteral("the installed copy failed the signature check"));
		}

		// 9.
		[[NSFileManager defaultManager] setAttributes:@{ NSFileModificationDate : [NSDate date] }
										 ofItemAtPath:installedPath.toNSString()
												error:nil];
		LSRegisterURL((__bridge CFURLRef) installed, true);
		return InstallResult{ true, QString(), staging, false };
	}
}

bool afterExit(const QString &, bool relaunch, QString *error) {
	if (!relaunch) {
		return true;
	}
	const QString bundlePath = toQString(installedURL().path);
	const bool started       = QProcess::startDetached(
		QStringLiteral("/bin/sh"),
		{ QStringLiteral("-c"),
		  QStringLiteral("while kill -0 \"$1\" 2>/dev/null; do sleep 0.2; done; exec /usr/bin/open \"$2\""),
		  QStringLiteral("sh"), QString::number(QCoreApplication::applicationPid()), bundlePath });
	if (!started && error) {
		*error = QStringLiteral("cannot schedule the restart");
	}
	return started;
}

void removeLeftover(const QString &path) {
	// The path comes from the state file: only remove item replacement directories.
	if (path.contains(QLatin1String("/NSIRD_")) || path.contains(QLatin1String("(A Document Being Saved By"))) {
		QDir(path).removeRecursively();
	}
}

} // namespace Updates
