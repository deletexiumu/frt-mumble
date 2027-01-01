// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "UpdateManifest.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

using namespace Updates;

namespace {
QByteArray readFixture(const char *name) {
	QFile file(QStringLiteral(FIXTURE_DIR "/") + QLatin1String(name));
	if (!file.open(QIODevice::ReadOnly)) {
		qFatal("Cannot read fixture %s", name);
	}
	return file.readAll();
}

QJsonObject cases() {
	return QJsonDocument::fromJson(readFixture("cases.json")).object();
}

QByteArray testKey() {
	return parsePublicKey(cases().value(QLatin1String("publicKey")).toString());
}

Manifest validManifest() {
	QString error;
	std::optional< Manifest > manifest = openManifest(readFixture("manifest.json"), testKey(), &error);
	if (!manifest) {
		qFatal("The fixture manifest does not open: %s", qPrintable(error));
	}
	return *manifest;
}
} // namespace

class TestUpdateManifest : public QObject {
	Q_OBJECT
private slots:
	void opensValidManifest();
	void rejectsInvalidEnvelopes_data();
	void rejectsInvalidEnvelopes();
	void rejectsOversizedEnvelope();
	void listsReleasesSince_data();
	void listsReleasesSince();
	void offersOnlyNewerReleases();
	void stripsOtherPlatforms();
	void parsesVersions();
	void checksAssetURLs();
	void checksPageURLs();
	void schedulesChecks();
};

void TestUpdateManifest::opensValidManifest() {
	const Manifest manifest    = validManifest();
	const QJsonObject expected = cases();
	QCOMPARE(manifest.sequence, static_cast< qint64 >(expected.value(QLatin1String("sequence")).toDouble()));

	const QJsonObject latest = expected.value(QLatin1String("latest")).toObject();
	QCOMPARE(manifest.latest.keys(), latest.keys());
	for (const QString &platform : latest.keys()) {
		const QJsonObject want      = latest.value(platform).toObject();
		const PlatformRelease &have = manifest.latest.value(platform);
		QCOMPARE(have.version, want.value(QLatin1String("version")).toString());
		QCOMPARE(have.tag, want.value(QLatin1String("tag")).toString());
		QCOMPARE(have.pageURL.toString(), want.value(QLatin1String("pageURL")).toString());
		QCOMPARE(have.arch, want.value(QLatin1String("arch")).toString());
		const QJsonArray files = want.value(QLatin1String("files")).toArray();
		QCOMPARE(have.files.size(), files.size());
		for (qsizetype i = 0; i < files.size(); ++i) {
			const QJsonObject file = files.at(i).toObject();
			QCOMPARE(have.files.at(i).name, file.value(QLatin1String("name")).toString());
			QCOMPARE(have.files.at(i).size, static_cast< qint64 >(file.value(QLatin1String("size")).toDouble()));
			QCOMPARE(have.files.at(i).sha256, file.value(QLatin1String("sha256")).toString().toLatin1());
			QStringList urls;
			for (const QUrl &url : have.files.at(i).urls) {
				urls.append(url.toString());
			}
			QStringList wantURLs;
			for (const QJsonValue &url : file.value(QLatin1String("urls")).toArray()) {
				wantURLs.append(url.toString());
			}
			QCOMPARE(urls, wantURLs);
		}
	}
	QCOMPARE(manifest.latest.value(PLATFORM_MACOS).installer()->name, QStringLiteral("frtble-1.7.4.dmg"));
	QCOMPARE(manifest.latest.value(PLATFORM_WINDOWS).installer()->name, QStringLiteral("frtble-1.7.3-x64.exe"));
	QVERIFY(!manifest.latest.value(PLATFORM_MACOS).fullPackage);
	const PlatformRelease windows = manifest.latest.value(PLATFORM_WINDOWS);
	QVERIFY(windows.fullPackage);
	QCOMPARE(windows.fullPackage->name, QStringLiteral("frtble-1.7.3-x64-full.frtpkg"));
	QCOMPARE(windows.fullPackage->urls.size(), 2);
	QCOMPARE(windows.deltaPackages.size(), 2);
	QCOMPARE(windows.deltaPackages.at(0).from, QStringLiteral("1.7.2"));
	QCOMPARE(windows.deltaPackages.at(0).file.name, QStringLiteral("frtble-1.7.3-x64-from-1.7.2.frtpkg"));
	QCOMPARE(windows.deltaPackages.at(1).from, QStringLiteral("1.7.1"));
	QCOMPARE(
		windows.deltaPackages.at(1).file.sha256,
		QByteArray(QCryptographicHash::hash("1.7.3 frtble-1.7.3-x64-from-1.7.1.frtpkg\n", QCryptographicHash::Sha256)
					   .toHex()));
	QCOMPARE(manifest.releases.size(), 4);
	QCOMPARE(manifest.releases.first().version, QStringLiteral("1.7.4"));
}

void TestUpdateManifest::rejectsInvalidEnvelopes_data() {
	QTest::addColumn< QByteArray >("envelope");
	for (const QJsonValue &value : cases().value(QLatin1String("invalid")).toArray()) {
		const QJsonObject entry = value.toObject();
		QTest::newRow(qPrintable(entry.value(QLatin1String("name")).toString()))
			<< entry.value(QLatin1String("envelope")).toString().toUtf8();
	}
}

void TestUpdateManifest::rejectsInvalidEnvelopes() {
	QFETCH(QByteArray, envelope);
	QString error;
	QVERIFY(!openManifest(envelope, testKey(), &error));
	QVERIFY(!error.isEmpty());
}

void TestUpdateManifest::rejectsOversizedEnvelope() {
	QByteArray envelope = readFixture("manifest.json");
	envelope.append(QByteArray(MAX_MANIFEST_BYTES, ' '));
	QVERIFY(!openManifest(envelope, testKey(), nullptr));
}

void TestUpdateManifest::listsReleasesSince_data() {
	QTest::addColumn< QString >("platform");
	QTest::addColumn< QString >("running");
	QTest::addColumn< QString >("offered");
	QTest::addColumn< QStringList >("versions");
	for (const QJsonValue &value : cases().value(QLatin1String("intermediate")).toArray()) {
		const QJsonObject entry = value.toObject();
		QStringList versions;
		for (const QJsonValue &version : entry.value(QLatin1String("versions")).toArray()) {
			versions.append(version.toString());
		}
		const QString platform = entry.value(QLatin1String("platform")).toString();
		const QString running  = entry.value(QLatin1String("running")).toString();
		QTest::newRow(qPrintable(platform + QLatin1Char(' ') + running))
			<< platform << running << entry.value(QLatin1String("offered")).toString() << versions;
	}
}

void TestUpdateManifest::listsReleasesSince() {
	QFETCH(QString, platform);
	QFETCH(QString, running);
	QFETCH(QString, offered);
	QFETCH(QStringList, versions);
	QStringList have;
	for (const ReleaseEntry &entry : releasesSince(validManifest(), platform, running, offered)) {
		have.append(entry.version);
	}
	QCOMPARE(have, versions);
}

void TestUpdateManifest::offersOnlyNewerReleases() {
	const Manifest manifest = validManifest();
	QCOMPARE(
		offer(manifest, PLATFORM_MACOS, QStringLiteral("arm64"), QStringLiteral("1.7.0"), QString(), false)->version,
		QStringLiteral("1.7.4"));
	QVERIFY(!offer(manifest, PLATFORM_MACOS, QStringLiteral("arm64"), QStringLiteral("1.7.4"), QString(), true));
	QVERIFY(!offer(manifest, PLATFORM_MACOS, QStringLiteral("arm64"), QStringLiteral("1.7.10"), QString(), true));
	QVERIFY(!offer(manifest, PLATFORM_MACOS, QStringLiteral("x64"), QStringLiteral("1.7.0"), QString(), true));
	// A skipped version is not offered automatically, but a manual check still shows it.
	QVERIFY(!offer(manifest, PLATFORM_WINDOWS, QStringLiteral("x64"), QStringLiteral("1.7.1"), QStringLiteral("1.7.3"),
				   false));
	QVERIFY(offer(manifest, PLATFORM_WINDOWS, QStringLiteral("x64"), QStringLiteral("1.7.1"), QStringLiteral("1.7.3"),
				  true));
	QVERIFY(!offer(manifest, QStringLiteral("linux"), QStringLiteral("x64"), QStringLiteral("1.7.0"), QString(), true));
}

void TestUpdateManifest::stripsOtherPlatforms() {
	const QString notes = QStringLiteral("<!-- platforms: macos windows -->\n"
										 "# Mumble 1.7.2\n\n"
										 "Both.\n\n"
										 "## macOS\n\n- mac only\n\n### Details\n\nmore mac\n\n"
										 "## Windows\n\n- windows only\n\n"
										 "## Both again\n\n```\n## macOS\n```\n");
	QCOMPARE(notesForPlatform(notes, PLATFORM_WINDOWS),
			 QStringLiteral("# Mumble 1.7.2\n\nBoth.\n\n\n- windows only\n\n## Both again\n\n```\n## macOS\n```"));
	QCOMPARE(notesForPlatform(notes, PLATFORM_MACOS),
			 QStringLiteral("# Mumble 1.7.2\n\nBoth.\n\n\n- mac only\n\n### Details\n\nmore mac\n\n## Both again\n\n"
							"```\n## macOS\n```"));
}

void TestUpdateManifest::parsesVersions() {
	QCOMPARE(*parseVersion(QStringLiteral("1.7.12")), (ReleaseVersion{ 1, 7, 12 }));
	QVERIFY(*parseVersion(QStringLiteral("1.7.10")) > *parseVersion(QStringLiteral("1.7.9")));
	QVERIFY(!parseVersion(QStringLiteral("1.7")));
	QVERIFY(!parseVersion(QStringLiteral("1.7.1-rc.1")));
	QVERIFY(!parseVersion(QStringLiteral("01.7.1")));
	QVERIFY(!parseVersion(QStringLiteral(" 1.7.1")));
	QCOMPARE(versionToString(ReleaseVersion{ 1, 7, 3 }), QStringLiteral("1.7.3"));
}

void TestUpdateManifest::checksAssetURLs() {
	QVERIFY(isAcceptableAssetURL(QUrl(QStringLiteral("https://dl.example.com/v1.7.4/Mumble-1.7.4.dmg"))));
	QVERIFY(!isAcceptableAssetURL(QUrl(QStringLiteral("http://dl.example.com/v1.7.4/Mumble-1.7.4.dmg"))));
	QVERIFY(!isAcceptableAssetURL(QUrl(QStringLiteral("https://user@dl.example.com/x"))));
	QVERIFY(!isAcceptableAssetURL(QUrl(QStringLiteral("file:///tmp/x"))));
	const QUrl feed(QStringLiteral("http://127.0.0.1:8000/update-manifest.json"));
	QVERIFY(isAcceptableAssetURL(QUrl(QStringLiteral("http://127.0.0.1:8000/v1.7.4/x.dmg")), feed));
	QVERIFY(!isAcceptableAssetURL(QUrl(QStringLiteral("http://127.0.0.1:8001/v1.7.4/x.dmg")), feed));
	QVERIFY(!isAcceptableAssetURL(QUrl(QStringLiteral("https://dl.example.com/x.dmg")), feed));
}

void TestUpdateManifest::checksPageURLs() {
	const QString repository = QStringLiteral("deletexiumu/frt-mumble");
	QVERIFY(isAcceptablePageURL(QUrl(QStringLiteral("https://github.com/deletexiumu/frt-mumble/releases/tag/v1.7.4")),
								repository));
	QVERIFY(
		!isAcceptablePageURL(QUrl(QStringLiteral("https://github.com/someone/else/releases/tag/v1.7.4")), repository));
	QVERIFY(
		!isAcceptablePageURL(QUrl(QStringLiteral("https://example.com/deletexiumu/frt-mumble/releases/")), repository));
	QVERIFY(!isAcceptablePageURL(QUrl(QStringLiteral("http://github.com/deletexiumu/frt-mumble/releases/tag/v1")),
								 repository));
}

void TestUpdateManifest::schedulesChecks() {
	const qint64 now = 1700000000;
	QVERIFY(isCheckDue(0, now, true));
	QVERIFY(isCheckDue(now + 10, now, false));
	QVERIFY(!isCheckDue(now - 600, now, true));
	QVERIFY(isCheckDue(now - MINIMUM_LAUNCH_GAP, now, true));
	QVERIFY(!isCheckDue(now - MINIMUM_LAUNCH_GAP, now, false));
	QVERIFY(isCheckDue(now - CHECK_INTERVAL, now, false));
}

QTEST_MAIN(TestUpdateManifest)
#include "TestUpdateManifest.moc"
