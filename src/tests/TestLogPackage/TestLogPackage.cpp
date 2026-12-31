// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "DebugLog.h"
#include "LogPackage.h"
#include "ReportProblemDialog.h"
#include "ZipWriter.h"

#include "Mumble.pb.h"

#include <QTemporaryDir>
#include <QtCore/QUrlQuery>
#include <QtCore/QtEndian>
#include <QtTest>

#include <cstdint>

namespace {

std::uint16_t read16(const QByteArray &data, qsizetype offset) {
	return qFromLittleEndian< quint16 >(data.constData() + offset);
}

std::uint32_t read32(const QByteArray &data, qsizetype offset) {
	return qFromLittleEndian< quint32 >(data.constData() + offset);
}

std::uint32_t adler32(const QByteArray &data) {
	std::uint32_t a = 1, b = 0;
	for (const char byte : data) {
		a = (a + static_cast< std::uint8_t >(byte)) % 65521;
		b = (b + a) % 65521;
	}
	return (b << 16) | a;
}

/// Inflates a raw deflate stream with qUncompress, which expects the length and a zlib stream (header, deflate data
/// and the Adler-32 checksum of the uncompressed data).
QByteArray inflate(const QByteArray &deflated, const QByteArray &expected) {
	char number[4];
	QByteArray zlib;
	qToBigEndian(static_cast< quint32 >(expected.size()), number);
	zlib.append(number, 4);
	zlib.append("\x78\xda", 2);
	zlib.append(deflated);
	qToBigEndian(adler32(expected), number);
	zlib.append(number, 4);
	return qUncompress(zlib);
}

} // namespace

class TestLogPackage : public QObject {
	Q_OBJECT

private slots:
	void crc32() {
		QCOMPARE(ZipWriter::crc32(QByteArray("123456789")), 0xCBF43926u);
		QCOMPARE(ZipWriter::crc32(QByteArray()), 0u);
	}

	void zipContainsTheFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("test.zip"));

		QByteArray log;
		for (int i = 0; i < 2000; ++i) {
			log += QStringLiteral("%1 日志 line\n").arg(i).toUtf8();
		}
		const QList< QPair< QString, QByteArray > > files = {
			{ QStringLiteral("logs/调试.log"), log },
			{ QStringLiteral("empty.txt"), QByteArray() },
			{ QStringLiteral("short.txt"), QByteArray("x") },
		};

		{
			ZipWriter zip(path);
			QVERIFY(zip.isOpen());
			for (const auto &file : files) {
				QVERIFY(zip.addFile(file.first, file.second));
			}
			QVERIFY(zip.close());
		}

		QFile file(path);
		QVERIFY(file.open(QIODevice::ReadOnly));
		const QByteArray zip = file.readAll();

		// End of central directory
		const qsizetype end = zip.size() - 22;
		QCOMPARE(read32(zip, end), 0x06054b50u);
		QCOMPARE(read16(zip, end + 10), static_cast< std::uint16_t >(files.size()));
		qsizetype entry = read32(zip, end + 16);

		for (const auto &expected : files) {
			QCOMPARE(read32(zip, entry), 0x02014b50u);
			const std::uint16_t method         = read16(zip, entry + 10);
			const std::uint32_t crc            = read32(zip, entry + 16);
			const std::uint32_t compressedSize = read32(zip, entry + 20);
			const std::uint32_t size           = read32(zip, entry + 24);
			const std::uint16_t nameLength     = read16(zip, entry + 28);
			const std::uint32_t offset         = read32(zip, entry + 42);
			QCOMPARE(QString::fromUtf8(zip.mid(entry + 46, nameLength)), expected.first);
			QCOMPARE(size, static_cast< std::uint32_t >(expected.second.size()));
			QCOMPARE(crc, ZipWriter::crc32(expected.second));

			QCOMPARE(read32(zip, offset), 0x04034b50u);
			QCOMPARE(read16(zip, offset + 26), nameLength);
			const QByteArray body = zip.mid(offset + 30 + nameLength, compressedSize);
			if (method == 0) {
				QCOMPARE(body, expected.second);
			} else {
				QCOMPARE(method, static_cast< std::uint16_t >(8));
				QVERIFY(compressedSize < size);
				QCOMPARE(inflate(body, expected.second), expected.second);
			}

			entry += 46 + nameLength;
		}
	}

	void secretsAreScrubbed() {
		const QString text = QStringLiteral("GET https://example.com/v1/models?key=AIzaSecretSecretSecret&x=1 failed\n"
											"Authorization: Bearer abc.def-123\n"
											"using sk-abcdefghijklmnopqrstuvwxyz\n"
											"password hunter22 and pw\n");
		const QString scrubbed = LogPackage::scrubSecrets(text, { QStringLiteral("hunter22"), QStringLiteral("pw") });
		QVERIFY(!scrubbed.contains(QLatin1String("AIzaSecret")));
		QVERIFY(scrubbed.contains(QLatin1String("?key=<hidden>&x=1")));
		QVERIFY(scrubbed.contains(QLatin1String("Bearer <hidden>")));
		QVERIFY(!scrubbed.contains(QLatin1String("sk-abc")));
		QVERIFY(!scrubbed.contains(QLatin1String("hunter22")));
		// Too short to be replaced without destroying other words
		QVERIFY(scrubbed.contains(QLatin1String("and pw")));
	}

	void serversAreHidden() {
		const QString text = QStringLiteral("Connecting to voice.Example.com and example.com (10.0.0.12:64738)\n"
											"version 1.5.0, Windows 10.0.22631, 300.1.1.1, 1.2.3.4.5\n");
		const QString hidden =
			LogPackage::hideServers(text, { QStringLiteral("example.com"), QStringLiteral("voice.example.com") });
		QCOMPARE(hidden, QStringLiteral("Connecting to <server> and <server> (<ip>:64738)\n"
										"version 1.5.0, Windows 10.0.22631, 300.1.1.1, 1.2.3.4.5\n"));
	}

	void settingsAreRedacted() {
		const nlohmann::json settings = {
			{ "certificate", "MIIsecret" },
			{ "network", { { "proxy_password", "secret" }, { "proxy_username", "me" } } },
			{ "empty", { { "proxy_password", "" } } },
			{ "list", { { { "api_key", "k" } } } },
		};
		const nlohmann::json redacted = DebugLog::redactSettings(settings);
		QCOMPARE(redacted["certificate"].get< std::string >(), std::string("<hidden>"));
		QCOMPARE(redacted["network"]["proxy_password"].get< std::string >(), std::string("<hidden>"));
		QCOMPARE(redacted["network"]["proxy_username"].get< std::string >(), std::string("me"));
		QCOMPARE(redacted["empty"]["proxy_password"].get< std::string >(), std::string());
		QCOMPARE(redacted["list"][0]["api_key"].get< std::string >(), std::string("<hidden>"));
	}

	void protoMessagesAreRedacted() {
		MumbleProto::Authenticate authenticate;
		authenticate.set_username("测试用户");
		authenticate.set_password("hunter22");
		authenticate.add_tokens("secret-token");
		const QString auth = DebugLog::describe(authenticate);
		QVERIFY2(auth.contains(QStringLiteral("测试用户")), qPrintable(auth));
		QVERIFY(!auth.contains(QLatin1String("hunter22")));
		QVERIFY(!auth.contains(QLatin1String("secret-token")));

		MumbleProto::CryptSetup crypt;
		crypt.set_key(std::string(16, 'k'));
		crypt.set_client_nonce(std::string(16, 'c'));
		const QString cryptText = DebugLog::describe(crypt);
		QVERIFY2(cryptText.contains(QLatin1String("<16 bytes>")), qPrintable(cryptText));
		QVERIFY(!cryptText.contains(QLatin1String("kkkk")));

		MumbleProto::UserState state;
		state.set_session(7);
		state.set_name("Alice");
		state.set_comment("private comment");
		state.set_channel_id(3);
		const QString stateText = DebugLog::describe(state);
		QVERIFY2(stateText.contains(QLatin1String("Alice")), qPrintable(stateText));
		QVERIFY(stateText.contains(QLatin1String("channel_id: 3")));
		QVERIFY(!stateText.contains(QLatin1String("private comment")));

		MumbleProto::ServerSync sync;
		sync.set_welcome_text(std::string(1000, 'w'));
		QVERIFY(DebugLog::describe(sync).size() < 300);
	}

	void issueUrlIsFilledIn() {
		const QUrl url = ReportProblemDialog::issueUrl(QStringLiteral("C++ crash & no sound\nsecond line"),
													   QStringLiteral("frtble-logs-1.zip"));
		QCOMPARE(url.host(), QStringLiteral("github.com"));
		QVERIFY(url.path().endsWith(QLatin1String("/issues/new")));

		const QString encoded = QString::fromLatin1(url.toEncoded());
		QVERIFY2(encoded.contains(QLatin1String("C%2B%2B")), qPrintable(encoded));

		const QUrlQuery query(url);
		QCOMPARE(query.queryItemValue(QStringLiteral("template")), QStringLiteral("bug_report.yml"));
		QCOMPARE(query.queryItemValue(QStringLiteral("title"), QUrl::FullyDecoded),
				 QStringLiteral("C++ crash & no sound"));
		QVERIFY(query.queryItemValue(QStringLiteral("logs"), QUrl::FullyDecoded)
					.contains(QLatin1String("frtble-logs-1.zip")));
	}
};

QTEST_GUILESS_MAIN(TestLogPackage)
#include "TestLogPackage.moc"
