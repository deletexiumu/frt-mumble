// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// Unpacks and installs the fixture packages that make_fixture.py builds with scripts/build_update_package.py.

#include "UpdatePackage.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QTemporaryDir>
#include <QtTest>

#include <functional>

using namespace Updates;

namespace {
const QString FIXTURES  = QStringLiteral(FIXTURE_DIR);
const QString FULL      = FIXTURES + QLatin1String("/packages/frtble-1.1.0-x64-full.frtpkg");
const QString DELTA     = FIXTURES + QLatin1String("/packages/frtble-1.1.0-x64-from-1.0.0.frtpkg");
const QString V1        = FIXTURES + QLatin1String("/v1.0.0");
const QString V2        = FIXTURES + QLatin1String("/v1.1.0");
const QString MAC_FULL  = FIXTURES + QLatin1String("/packages/frtble-1.1.0-macos-arm64-full.frtpkg");
const QString MAC_DELTA = FIXTURES + QLatin1String("/packages/frtble-1.1.0-macos-arm64-from-1.0.0.frtpkg");
const QString MAC_V1    = FIXTURES + QLatin1String("/mac-v1.0.0");
const QString MAC_V2    = FIXTURES + QLatin1String("/mac-v1.1.0");

/// Relative path -> content of every file below dir, without PORTABLE_FILE.
QMap< QString, QByteArray > contents(const QString &dir) {
	QMap< QString, QByteArray > result;
	QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
	while (it.hasNext()) {
		const QString path = it.next();
		const QString name = QDir(dir).relativeFilePath(path);
		if (name == PORTABLE_FILE) {
			continue;
		}
		QFile file(path);
		if (file.open(QIODevice::ReadOnly)) {
			result.insert(name, file.readAll());
		}
	}
	return result;
}

/// A copy of a fixture version with the PORTABLE_FILE that lists its files.
bool copyVersion(const QString &from, const QString &to) {
	QJsonArray list;
	const QMap< QString, QByteArray > files = contents(from);
	for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
		QDir().mkpath(QFileInfo(to + QLatin1Char('/') + it.key()).absolutePath());
		QFile file(to + QLatin1Char('/') + it.key());
		if (!file.open(QIODevice::WriteOnly) || file.write(it.value()) != it.value().size()) {
			return false;
		}
		list.append(it.key());
	}
	QFile portable(to + QLatin1Char('/') + PORTABLE_FILE);
	return portable.open(QIODevice::WriteOnly)
		   && portable.write(
				  QJsonDocument(QJsonObject{ { QStringLiteral("format"), 1 }, { QStringLiteral("files"), list } })
					  .toJson())
				  > 0;
}

QStringList portableList(const QString &dir) {
	QFile file(dir + QLatin1Char('/') + PORTABLE_FILE);
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	QStringList result;
	for (const QJsonValue &value :
		 QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("files")).toArray()) {
		result.append(value.toString());
	}
	result.sort();
	return result;
}

QStringList sorted(QStringList list) {
	list.sort();
	return list;
}

/// A copy of a package whose JSON header is changed by edit.
QString withHeader(const QString &package, const QString &to, const std::function< void(QJsonObject &) > &edit) {
	QFile file(package);
	if (!file.open(QIODevice::ReadOnly)) {
		return QString();
	}
	const QByteArray data = file.readAll();
	const quint32 length  = quint32(static_cast< unsigned char >(data[8]))
						   | (quint32(static_cast< unsigned char >(data[9])) << 8)
						   | (quint32(static_cast< unsigned char >(data[10])) << 16)
						   | (quint32(static_cast< unsigned char >(data[11])) << 24);
	QJsonObject header = QJsonDocument::fromJson(data.mid(12, length)).object();
	edit(header);
	const QByteArray json = QJsonDocument(header).toJson(QJsonDocument::Compact);
	QByteArray result     = data.left(8);
	for (int i = 0; i < 4; ++i) {
		result.append(static_cast< char >((json.size() >> (8 * i)) & 0xff));
	}
	result += json + data.mid(12 + length);
	QFile out(to);
	if (!out.open(QIODevice::WriteOnly) || out.write(result) != result.size()) {
		return QString();
	}
	return to;
}

/// Checks the app that the macOS fixture packages produce.
void verifyMacApp(const QString &app) {
	QCOMPARE(contents(app), contents(MAC_V2));
	QVERIFY(QFileInfo(app + QLatin1String("/Contents/Codecs")).isDir());
#ifndef Q_OS_WIN
	QVERIFY(QFileInfo(app + QLatin1String("/Contents/MacOS/frtble")).isExecutable());
	QVERIFY(!QFileInfo(app + QLatin1String("/Contents/Info.plist")).isExecutable());
	QVERIFY(!QFileInfo(app + QLatin1String("/Contents/_CodeSignature/CodeResources")).isExecutable());
#endif
}
} // namespace

class TestUpdatePackage : public QObject {
	Q_OBJECT

private slots:
	void installsFullPackageIntoEmptyFolder();
	void updatesPortableCopyWithDelta();
	void movesInstalledCopyWithDelta();
	void asksForFullPackageWhenBaseDiffers();
	void rejectsWrongVersion();
	void rejectsDamagedPackage();
	void rollsBackWhenMoveFails();
	void checksPaths();
	void buildsMacAppFromDelta();
	void buildsMacAppFromFullPackage();
	void asksForFullMacPackageWhenAppDiffers();
	void rejectsModesOutsideFormat2();
};

void TestUpdatePackage::installsFullPackageIntoEmptyFolder() {
	QTemporaryDir work;
	const QString target        = work.filePath(QStringLiteral("frtble"));
	const UnpackResult unpacked = unpackPackage(FULL, QStringLiteral("1.1.0"), work.filePath(QStringLiteral("none")),
												target, work.filePath(QStringLiteral("staging")));
	QVERIFY2(unpacked.succeeded, qPrintable(unpacked.error));
	QCOMPARE(sorted(unpacked.staged), QStringList({ "added.dll", "licenses/gpl.txt", "mumble.exe", "speexdsp.dll" }));
	const SwapResult swapped =
		swapIn(unpacked, work.filePath(QStringLiteral("staging")), target, work.filePath(QStringLiteral("old")));
	QVERIFY2(swapped.succeeded, qPrintable(swapped.error));
	QCOMPARE(contents(target), contents(V2));
	QCOMPARE(portableList(target), QStringList({ "added.dll", "licenses/gpl.txt", "mumble.exe", "speexdsp.dll" }));
}

void TestUpdatePackage::updatesPortableCopyWithDelta() {
	QTemporaryDir work;
	const QString target = work.filePath(QStringLiteral("frtble"));
	QVERIFY(copyVersion(V1, target));
	const QString staging = work.filePath(QStringLiteral("frtble/.frtble-update/new"));
	const QString backup  = work.filePath(QStringLiteral("frtble/.frtble-update/old"));

	const UnpackResult unpacked = unpackPackage(DELTA, QStringLiteral("1.1.0"), target, target, staging);
	QVERIFY2(unpacked.succeeded, qPrintable(unpacked.error));
	// Unchanged files are left alone.
	QCOMPARE(sorted(unpacked.staged), QStringList({ "added.dll", "mumble.exe" }));
	const SwapResult swapped = swapIn(unpacked, staging, target, backup);
	QVERIFY2(swapped.succeeded, qPrintable(swapped.error));

	QMap< QString, QByteArray > installed = contents(target);
	for (auto it = installed.begin(); it != installed.end();) {
		it = it.key().startsWith(QLatin1String(".frtble-update/")) ? installed.erase(it) : std::next(it);
	}
	QCOMPARE(installed, contents(V2));
	QMap< QString, QByteArray > replaced = contents(backup);
	QCOMPARE(replaced.keys(), QStringList({ "mumble.exe", "removed.dll" }));
	QCOMPARE(replaced.value(QStringLiteral("mumble.exe")), contents(V1).value(QStringLiteral("mumble.exe")));
	QCOMPARE(portableList(target), QStringList({ "added.dll", "licenses/gpl.txt", "mumble.exe", "speexdsp.dll" }));
}

void TestUpdatePackage::movesInstalledCopyWithDelta() {
	// The files of the MSI installation are the base; the portable copy does not exist yet.
	QTemporaryDir work;
	const QString target = work.filePath(QStringLiteral("frtble"));
	const UnpackResult unpacked =
		unpackPackage(DELTA, QStringLiteral("1.1.0"), V1, target, work.filePath(QStringLiteral("staging")));
	QVERIFY2(unpacked.succeeded, qPrintable(unpacked.error));
	QCOMPARE(sorted(unpacked.staged), QStringList({ "added.dll", "licenses/gpl.txt", "mumble.exe", "speexdsp.dll" }));
	QVERIFY(swapIn(unpacked, work.filePath(QStringLiteral("staging")), target, work.filePath(QStringLiteral("old")))
				.succeeded);
	QCOMPARE(contents(target), contents(V2));
	QCOMPARE(contents(V1).size(), 4);
}

void TestUpdatePackage::asksForFullPackageWhenBaseDiffers() {
	QTemporaryDir work;
	const QString target = work.filePath(QStringLiteral("frtble"));
	QVERIFY(copyVersion(V1, target));
	QFile changed(target + QLatin1String("/speexdsp.dll"));
	QVERIFY(changed.open(QIODevice::Append));
	changed.write("x");
	changed.close();
	const QMap< QString, QByteArray > before = contents(target);

	const UnpackResult unpacked =
		unpackPackage(DELTA, QStringLiteral("1.1.0"), target, target, work.filePath(QStringLiteral("staging")));
	QVERIFY(!unpacked.succeeded);
	QVERIFY(unpacked.needsFullPackage);
	QCOMPARE(contents(target), before);

	QFile patched(target + QLatin1String("/mumble.exe"));
	QVERIFY(patched.open(QIODevice::Append));
	patched.write("x");
	patched.close();
	const UnpackResult again =
		unpackPackage(DELTA, QStringLiteral("1.1.0"), target, target, work.filePath(QStringLiteral("staging2")));
	QVERIFY(!again.succeeded);
	QVERIFY(again.needsFullPackage);
}

void TestUpdatePackage::rejectsWrongVersion() {
	QTemporaryDir work;
	const UnpackResult unpacked =
		unpackPackage(FULL, QStringLiteral("1.2.0"), V1, work.filePath(QStringLiteral("frtble")),
					  work.filePath(QStringLiteral("staging")));
	QVERIFY(!unpacked.succeeded);
	QVERIFY(!unpacked.needsFullPackage);
}

void TestUpdatePackage::rejectsDamagedPackage() {
	QFile original(DELTA);
	QVERIFY(original.open(QIODevice::ReadOnly));
	const QByteArray data = original.readAll();
	QTemporaryDir work;

	const auto unpackVariant = [&work](const QByteArray &variant, const QString &name) {
		QFile file(work.filePath(name));
		if (!file.open(QIODevice::WriteOnly) || file.write(variant) != variant.size()) {
			return UnpackResult();
		}
		file.close();
		return unpackPackage(file.fileName(), QStringLiteral("1.1.0"), V1,
							 work.filePath(name + QLatin1String("-target")),
							 work.filePath(name + QLatin1String("-staging")));
	};

	QByteArray flipped           = data;
	flipped[flipped.size() - 20] = static_cast< char >(flipped[flipped.size() - 20] ^ 0x55);
	QVERIFY(!unpackVariant(flipped, QStringLiteral("flipped")).succeeded);
	QVERIFY(!unpackVariant(data.left(data.size() - 1), QStringLiteral("short")).succeeded);
	QVERIFY(!unpackVariant(data + "x", QStringLiteral("long")).succeeded);
	QByteArray magic = data;
	magic[0]         = 'X';
	QVERIFY(!unpackVariant(magic, QStringLiteral("magic")).succeeded);
	QByteArray path = data;
	path.replace("\"added.dll\"", "\"../ad.dll\"");
	QVERIFY(!unpackVariant(path, QStringLiteral("path")).succeeded);
	QVERIFY(unpackVariant(data, QStringLiteral("intact")).succeeded);
}

void TestUpdatePackage::rollsBackWhenMoveFails() {
	QTemporaryDir work;
	const QString target = work.filePath(QStringLiteral("frtble"));
	QVERIFY(copyVersion(V1, target));
	const QMap< QString, QByteArray > before = contents(target);
	const QString staging                    = work.filePath(QStringLiteral("staging"));
	const QString backup                     = work.filePath(QStringLiteral("old"));
	const UnpackResult unpacked              = unpackPackage(DELTA, QStringLiteral("1.1.0"), target, target, staging);
	QVERIFY(unpacked.succeeded);
	// The staged files are added.dll, then mumble.exe: moving the old mumble.exe aside fails, after added.dll
	// is in place already.
	QVERIFY(QDir().mkpath(backup));
	QFile blocker(backup + QLatin1String("/mumble.exe"));
	QVERIFY(blocker.open(QIODevice::WriteOnly));
	blocker.close();

	const SwapResult swapped = swapIn(unpacked, staging, target, backup);
	QVERIFY(!swapped.succeeded);
	QCOMPARE(contents(target), before);
	QCOMPARE(portableList(target), QStringList({ "licenses/gpl.txt", "mumble.exe", "removed.dll", "speexdsp.dll" }));
	QVERIFY(QFileInfo::exists(staging + QLatin1String("/added.dll")));
}

void TestUpdatePackage::checksPaths() {
	QVERIFY(isAcceptablePackagePath(QStringLiteral("mumble.exe")));
	QVERIFY(isAcceptablePackagePath(QStringLiteral("licenses/gpl.txt")));
	QVERIFY(!isAcceptablePackagePath(QString()));
	QVERIFY(!isAcceptablePackagePath(PORTABLE_FILE));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("../mumble.exe")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("/mumble.exe")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("a//b")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral(".frtble-update/x")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("a\\b")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("C:x")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("mumble.exe.")));
	QVERIFY(isAcceptablePackagePath(QStringLiteral("Contents/_CodeSignature/CodeResources")));
	QVERIFY(!isAcceptablePackagePath(QStringLiteral("Contents/-x")));
}

void TestUpdatePackage::buildsMacAppFromDelta() {
	QTemporaryDir work;
	const QString app           = work.filePath(QStringLiteral("staging/frtble.app"));
	const UnpackResult unpacked = unpackPackage(MAC_DELTA, QStringLiteral("1.1.0"), MAC_V1, QString(), app);
	QVERIFY2(unpacked.succeeded, qPrintable(unpacked.error));
	QVERIFY(unpacked.header.hasModes);
	QCOMPARE(unpacked.header.dirs, QStringList({ "Contents", "Contents/Codecs", "Contents/MacOS", "Contents/Resources",
												 "Contents/_CodeSignature" }));
	verifyMacApp(app);
	// The base is only read.
	QCOMPARE(contents(MAC_V1).size(), 4);
}

void TestUpdatePackage::buildsMacAppFromFullPackage() {
	QTemporaryDir work;
	const QString app = work.filePath(QStringLiteral("staging/frtble.app"));
	const UnpackResult unpacked =
		unpackPackage(MAC_FULL, QStringLiteral("1.1.0"), work.filePath(QStringLiteral("none")), QString(), app);
	QVERIFY2(unpacked.succeeded, qPrintable(unpacked.error));
	verifyMacApp(app);
}

void TestUpdatePackage::asksForFullMacPackageWhenAppDiffers() {
	QTemporaryDir work;
	// Unchanged files are copied from the installed app and must be the ones of the base version too.
	const QString installed = work.filePath(QStringLiteral("frtble.app"));
	QVERIFY(copyVersion(MAC_V1, installed));
	QFile changed(installed + QLatin1String("/Contents/_CodeSignature/CodeResources"));
	QVERIFY(changed.open(QIODevice::Append));
	changed.write("x");
	changed.close();
	const UnpackResult unpacked = unpackPackage(MAC_DELTA, QStringLiteral("1.1.0"), installed, QString(),
												work.filePath(QStringLiteral("staging/frtble.app")));
	QVERIFY(!unpacked.succeeded);
	QVERIFY(unpacked.needsFullPackage);
}

void TestUpdatePackage::rejectsModesOutsideFormat2() {
	QTemporaryDir work;
	const auto unpack = [&work](const QString &package) {
		return unpackPackage(package, QStringLiteral("1.1.0"), V1, QString(),
							 work.filePath(QFileInfo(package).fileName() + QLatin1String("-staging")));
	};
	const QString executable = withHeader(DELTA, work.filePath(QStringLiteral("executable")), [](QJsonObject &header) {
		QJsonArray files  = header.value(QLatin1String("files")).toArray();
		QJsonObject first = files.at(0).toObject();
		first.insert(QLatin1String("executable"), true);
		files.replace(0, first);
		header.insert(QLatin1String("files"), files);
	});
	QVERIFY(!executable.isEmpty());
	QVERIFY(!unpack(executable).succeeded);
	const QString dirs = withHeader(DELTA, work.filePath(QStringLiteral("dirs")), [](QJsonObject &header) {
		header.insert(QLatin1String("dirs"), QJsonArray({ QStringLiteral("licenses") }));
	});
	QVERIFY(!unpack(dirs).succeeded);
	const QString same = withHeader(DELTA, work.filePath(QStringLiteral("same")), [](QJsonObject &) {});
	QVERIFY2(unpack(same).succeeded, qPrintable(unpack(same).error));
	const QString future = withHeader(MAC_DELTA, work.filePath(QStringLiteral("future")),
									  [](QJsonObject &header) { header.insert(QLatin1String("format"), 3); });
	QVERIFY(!unpackPackage(future, QStringLiteral("1.1.0"), MAC_V1, QString(), work.filePath(QStringLiteral("f")))
				 .succeeded);
	const QString badDir = withHeader(MAC_DELTA, work.filePath(QStringLiteral("baddir")), [](QJsonObject &header) {
		header.insert(QLatin1String("dirs"), QJsonArray({ QStringLiteral("../x") }));
	});
	QVERIFY(!unpackPackage(badDir, QStringLiteral("1.1.0"), MAC_V1, QString(), work.filePath(QStringLiteral("b")))
				 .succeeded);
}

QTEST_GUILESS_MAIN(TestUpdatePackage)
#include "TestUpdatePackage.moc"
