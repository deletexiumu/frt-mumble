// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "LogPackage.h"

#include "Branding.h"
#include "Database.h"
#include "DebugLog.h"
#include "JSONSerialization.h"
#include "ServerHandler.h"
#include "ZipWriter.h"
#include "Global.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>

#include <algorithm>

namespace LogPackage {

namespace {

	constexpr int MIN_PASSWORD_CHARS = 4;
#ifdef Q_OS_MACOS
	constexpr int CRASH_REPORT_DAYS = 30;
	constexpr int MAX_CRASH_REPORTS = 10;
#endif
#ifdef Q_OS_WIN
	constexpr int EVENT_LOG_TIMEOUT = 10000;
#endif

	struct Scrubber {
		QStringList passwords;
		QStringList hosts;
		bool hideServers;

		QString apply(const QString &text) const {
			const QString scrubbed = scrubSecrets(text, passwords);
			return hideServers ? LogPackage::hideServers(scrubbed, hosts) : scrubbed;
		}
	};

	/// The server names and passwords that the user has entered.
	void collectServers(QStringList &hosts, QStringList &passwords) {
		if (Global::get().db) {
			for (const FavoriteServer &server : Global::get().db->getFavorites()) {
				hosts << server.qsHostname;
				passwords << server.qsPassword;
			}
		}
		if (const ServerHandlerPtr sh = Global::get().sh) {
			QString host, user, password;
			unsigned short port = 0;
			sh->getConnectionInfo(host, port, user, password);
			hosts << host;
			passwords << password;
		}
	}

	bool addTextFile(ZipWriter &zip, const QString &name, const QString &path, const Scrubber &scrubber) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			return true;
		}
		const QString text = QString::fromUtf8(file.readAll());
		return zip.addFile(name, scrubber.apply(text).toUtf8(), QFileInfo(path).lastModified());
	}

	bool addLogFiles(ZipWriter &zip, const QString &folder, const QStringList &paths, const Scrubber &scrubber) {
		for (const QString &path : paths) {
			if (!addTextFile(zip, folder + QLatin1Char('/') + QFileInfo(path).fileName(), path, scrubber)) {
				return false;
			}
		}
		return true;
	}

#ifdef Q_OS_MACOS
	QStringList crashReports() {
		const QDateTime oldest = QDateTime::currentDateTime().addDays(-CRASH_REPORT_DAYS);
		QFileInfoList reports;
		const QString base = QDir::homePath() + QLatin1String("/Library/Logs/DiagnosticReports");
		for (const QString &dir : QStringList{ base, QString(base + QLatin1String("/Retired")) }) {
			for (const QFileInfo &info : QDir(dir).entryInfoList(
					 { QStringLiteral("Mumble*"), Branding::name() + QLatin1Char('*') }, QDir::Files)) {
				if (info.lastModified() >= oldest) {
					reports << info;
				}
			}
		}
		std::sort(reports.begin(), reports.end(),
				  [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });

		QStringList paths;
		for (const QFileInfo &info : reports.mid(0, MAX_CRASH_REPORTS)) {
			paths << info.absoluteFilePath();
		}
		return paths;
	}
#endif

#ifdef Q_OS_WIN
	/// The crashes and hangs of this program that Windows recorded.
	QString crashEvents() {
		QProcess process;
		process.start(QStringLiteral("wevtutil"),
					  { QStringLiteral("qe"), QStringLiteral("Application"),
						QStringLiteral("/q:*[System[(EventID=1000 or EventID=1001 or EventID=1002)]]"),
						QStringLiteral("/c:200"), QStringLiteral("/rd:true"), QStringLiteral("/f:text") });
		if (!process.waitForFinished(EVENT_LOG_TIMEOUT)) {
			process.kill();
			return QStringLiteral("wevtutil did not finish\n");
		}

		const QString output = QString::fromLocal8Bit(process.readAllStandardOutput());
		static const QRegularExpression eventStart(QStringLiteral("^(?=Event\\[\\d+\\])"),
												   QRegularExpression::MultilineOption);
		QStringList events;
		for (const QString &event : output.split(eventStart, Qt::SkipEmptyParts)) {
			if (event.contains(QLatin1String("mumble"), Qt::CaseInsensitive)) {
				events << event.trimmed();
			}
		}
		if (events.isEmpty()) {
			return QStringLiteral("No crash or hang of this program was recorded.\n");
		}
		return events.join(QLatin1String("\n\n")) + QLatin1Char('\n');
	}
#endif

	QString readme(const Options &options) {
		QStringList lines;
		lines << QStringLiteral("%1 log package, created %2")
					 .arg(Branding::name(), QDateTime::currentDateTime().toString(Qt::ISODate));
		lines << QString();
		if (!options.description.trimmed().isEmpty()) {
			lines << QStringLiteral("Problem description:") << options.description.trimmed() << QString();
		}
		lines << QStringLiteral("Contents:");
		lines << QStringLiteral("- system-info.txt: version, system, screens and audio devices");
		lines << QStringLiteral("- settings.json: the settings, without passwords and certificates");
		lines << QStringLiteral("- debug-log/: the debug log (only written while it is turned on)");
		lines << QStringLiteral("- log/: the regular log");
#ifdef Q_OS_MACOS
		lines << QStringLiteral("- crash-reports/: crash reports of the last %1 days").arg(CRASH_REPORT_DAYS);
#endif
#ifdef Q_OS_WIN
		lines << QStringLiteral("- crash-events.txt: crashes and hangs recorded by Windows");
#endif
		lines << QString();
		lines << QStringLiteral("API keys, tokens and saved server passwords were replaced.");
		if (options.hideServers) {
			lines << QStringLiteral("Server names and IPv4 addresses were replaced.");
		}
		return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
	}

} // namespace

QString defaultPath() {
	QString folder = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	if (folder.isEmpty() || !QDir(folder).exists()) {
		folder = QDir::homePath();
	}
	return QDir(folder).filePath(
		QStringLiteral("%1-logs-%2.zip")
			.arg(Branding::name(), QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
}

bool create(const QString &path, const Options &options, QString &error) {
	if (DebugLog::enabled()) {
		DebugLog::write("debug", QStringLiteral("Creating a log package"));
		DebugLog::writeSnapshot();
	}

	Scrubber scrubber;
	scrubber.hideServers = options.hideServers;
	collectServers(scrubber.hosts, scrubber.passwords);

	ZipWriter zip(path);
	if (!zip.isOpen()) {
		error = zip.errorString();
		return false;
	}

	const QString folder = Branding::name() + QLatin1String("-logs/");
	bool ok              = zip.addFile(folder + QLatin1String("README.txt"), readme(options).toUtf8());

	QString system = DebugLog::systemSummary() + QLatin1Char('\n') + DebugLog::audioDevices();
	system += QStringLiteral("\nDebug log turned on: %1\n").arg(DebugLog::enabled() ? 1 : 0);
	ok = ok && zip.addFile(folder + QLatin1String("system-info.txt"), scrubber.apply(system).toUtf8());

	const nlohmann::json settings = DebugLog::redactSettings(nlohmann::json(Global::get().s));
	ok                            = ok
		 && zip.addFile(
			 folder + QLatin1String("settings.json"),
			 scrubber
				 .apply(QString::fromStdString(settings.dump(4, ' ', false, nlohmann::json::error_handler_t::replace)))
				 .toUtf8());

	ok = ok && addLogFiles(zip, folder + QLatin1String("debug-log"), DebugLog::files(), scrubber);
	ok = ok && addLogFiles(zip, folder + QLatin1String("log"), DebugLog::regularLogFiles(), scrubber);
#ifdef Q_OS_MACOS
	ok = ok && addLogFiles(zip, folder + QLatin1String("crash-reports"), crashReports(), scrubber);
#endif
#ifdef Q_OS_WIN
	ok = ok && zip.addFile(folder + QLatin1String("crash-events.txt"), scrubber.apply(crashEvents()).toUtf8());
#endif

	if (!zip.close() || !ok) {
		error = zip.errorString();
		QFile::remove(path);
		return false;
	}
	return true;
}

QString scrubSecrets(QString text, const QStringList &passwords) {
	static const QRegularExpression queryKey(
		QStringLiteral("([?&](?:key|api_key|apikey|token|access_token|password)=)[^&\\s\"'<>]+"),
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression bearer(QStringLiteral("(Bearer\\s+)[A-Za-z0-9._~+/=-]+"),
										   QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression knownKeys(
		QStringLiteral("\\b(?:sk-[A-Za-z0-9_-]{16,}|AIza[0-9A-Za-z_-]{30,}|xai-[A-Za-z0-9]{20,})"));

	text.replace(queryKey, QStringLiteral("\\1<hidden>"));
	text.replace(bearer, QStringLiteral("\\1<hidden>"));
	text.replace(knownKeys, QStringLiteral("<hidden key>"));
	for (const QString &password : passwords) {
		if (password.size() >= MIN_PASSWORD_CHARS) {
			text.replace(password, QStringLiteral("<hidden password>"));
		}
	}
	return text;
}

QString hideServers(QString text, const QStringList &hosts) {
	QStringList sorted;
	for (const QString &host : hosts) {
		const QString trimmed = host.trimmed();
		if (!trimmed.isEmpty() && !sorted.contains(trimmed, Qt::CaseInsensitive)) {
			sorted << trimmed;
		}
	}
	// Longer names first, so that a name that contains another one is replaced as a whole
	std::sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
	for (const QString &host : sorted) {
		text.replace(host, QStringLiteral("<server>"), Qt::CaseInsensitive);
	}

	static const QRegularExpression ipv4(QStringLiteral("(?<![\\d.])(?:(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)\\.){3}"
														"(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)(?![\\d.])"));
	text.replace(ipv4, QStringLiteral("<ip>"));
	return text;
}

} // namespace LogPackage
