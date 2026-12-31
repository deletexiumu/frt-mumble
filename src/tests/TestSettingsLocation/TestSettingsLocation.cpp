// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Settings.h"
#include "SettingsLocation.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestSettingsLocation : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;

	QString pointerFile() const {
		return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
			   + QLatin1String("/settings_location.txt");
	}

private slots:
	void initTestCase() {
		QStandardPaths::setTestModeEnabled(true);
		QCoreApplication::setOrganizationName(QLatin1String("MumbleTest"));
		QCoreApplication::setApplicationName(QLatin1String("TestSettingsLocation"));
		QVERIFY(m_dir.isValid());
		cleanup();
	}

	void cleanup() { QVERIFY(SettingsLocation::setChosenPath({})); }

	void noChoiceByDefault() {
		QVERIFY(!QFile::exists(pointerFile()));
		QVERIFY(SettingsLocation::chosenPath().isEmpty());
	}

	void remembersChosenPath() {
		const QString path = m_dir.filePath(QLatin1String("sub/../chosen.json"));

		QVERIFY(SettingsLocation::setChosenPath(path));
		QVERIFY(QFile::exists(pointerFile()));
		QCOMPARE(SettingsLocation::chosenPath(), m_dir.filePath(QLatin1String("chosen.json")));

		QVERIFY(SettingsLocation::setChosenPath({}));
		QVERIFY(!QFile::exists(pointerFile()));
		QVERIFY(SettingsLocation::chosenPath().isEmpty());
	}

	void defaultLocationForgetsChoice() {
		QVERIFY(SettingsLocation::setChosenPath(m_dir.filePath(QLatin1String("chosen.json"))));
		QVERIFY(SettingsLocation::setChosenPath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
												+ QLatin1String("/mumble_settings.json")));
		QVERIFY(!QFile::exists(pointerFile()));
	}

	void ignoresRelativePath() {
		QFile file(pointerFile());
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("relative/settings.json\n");
		file.close();

		QVERIFY(SettingsLocation::chosenPath().isEmpty());
	}

	void savesToChosenFile() {
		const QString path = m_dir.filePath(QLatin1String("saved/settings.json"));
		QVERIFY(SettingsLocation::setChosenPath(path));

		Settings settings;
		settings.iMaxLogBlocks = 123;
		QCOMPARE(settings.currentLocation(), path);
		settings.save();

		QVERIFY(QFile::exists(path));
	}

	void loadsChosenFile() {
		const QString path = m_dir.filePath(QLatin1String("loaded.json"));

		Settings saved;
		saved.iMaxLogBlocks = 456;
		saved.save(path);
		QVERIFY(SettingsLocation::setChosenPath(path));

		Settings loaded;
		loaded.load(true);

		QCOMPARE(loaded.iMaxLogBlocks, 456);
		QCOMPARE(loaded.settingsLocation, path);
	}
};

QTEST_MAIN(TestSettingsLocation)
#include "TestSettingsLocation.moc"
