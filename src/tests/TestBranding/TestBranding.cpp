// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include <QtCore/QCoreApplication>
#include <QtCore/QTranslator>
#include <QtTest>

#include "Branding.h"

/// Knows two texts
class German : public QTranslator {
public:
	bool isEmpty() const override { return false; }
	QString translate(const char *, const char *sourceText, const char *, int) const override {
		const QByteArray text(sourceText);
		if (text == "Restart Mumble?") {
			return QStringLiteral("Mumble neu starten?");
		}
		if (text == "Mumble server") {
			return QStringLiteral("Mumble-Server");
		}
		return {};
	}
};

class TestBranding : public QObject {
	Q_OBJECT

private slots:
	void initTestCase() {
		QCoreApplication::installTranslator(&m_german);
		QCoreApplication::installTranslator(&m_branding);
	}

	void cleanupTestCase() {
		QCoreApplication::removeTranslator(&m_branding);
		QCoreApplication::removeTranslator(&m_german);
	}

	void translated() { QCOMPARE(text("Restart Mumble?"), Branding::name() + QStringLiteral(" neu starten?")); }

	void untranslated() {
		QCOMPARE(text("Welcome to Mumble."), QStringLiteral("Welcome to %1.").arg(Branding::name()));
		QCOMPARE(text("Quit"), QStringLiteral("Quit"));
	}

	void aboutTheOriginal() {
		QCOMPARE(text("Mumble server"), QStringLiteral("Mumble-Server"));
		QCOMPARE(text("Based on Mumble %1"), QStringLiteral("Based on Mumble %1"));
	}

	void plural() {
		QCOMPARE(QCoreApplication::translate("Context", "Mumble has %n users", nullptr, 3),
				 QStringLiteral("%1 has 3 users").arg(Branding::name()));
	}

private:
	static QString text(const char *source) { return QCoreApplication::translate("Context", source); }

	German m_german;
	Branding::Translator m_branding{ { &m_german } };
};

QTEST_MAIN(TestBranding)
#include "TestBranding.moc"
