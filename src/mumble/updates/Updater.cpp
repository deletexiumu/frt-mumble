// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Updater.h"

#include "Log.h"
#include "MainWindow.h"
#include "UpdateDialog.h"
#include "UpdatePackage.h"
#include "Version.h"
#include "Global.h"

#include <QtConcurrent/QtConcurrent>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QSysInfo>
#include <QtGui/QAction>
#include <QtGui/QDesktopServices>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Updates {

namespace {
	constexpr int FIRST_CHECK_DELAY_MS     = 10 * 1000;
	constexpr int WAKE_INTERVAL_MS         = 60 * 60 * 1000;
	constexpr int MANIFEST_TIMEOUT_MS      = 15 * 1000;
	constexpr int DOWNLOAD_IDLE_TIMEOUT_MS = 60 * 1000;
	constexpr int MAX_REDIRECTS            = 5;

	const QString STATE_FILE = QStringLiteral("update_state.json");

	QString envValue(const char *name) { return QProcessEnvironment::systemEnvironment().value(QLatin1String(name)); }
} // namespace

Updater::Updater(QObject *parent)
	: QObject(parent), m_nam(new QNetworkAccessManager(this)), m_restartAction(new QAction(this)),
	  m_downloadHash(QCryptographicHash::Sha256) {
	m_runningVersion = ::Version::getRelease();
	// Lets a test build pretend to be older, to try the whole update on a real installation.
	const QString fakeVersion = envValue("MUMBLE_UPDATE_FAKE_VERSION");
	if (parseVersion(fakeVersion)) {
		m_runningVersion = fakeVersion;
	}
#if defined(Q_OS_MACOS)
	m_platform = PLATFORM_MACOS;
#elif defined(Q_OS_WIN)
	m_platform = PLATFORM_WINDOWS;
#endif
	const QString cpu = QSysInfo::buildCpuArchitecture();
	m_arch            = cpu == QLatin1String("x86_64") ? QStringLiteral("x64") : cpu;

	const QUrl testFeed(envValue("MUMBLE_UPDATE_FEED_URL"));
	if (testFeed.isValid() && !testFeed.isRelative()) {
		m_testFeed  = testFeed;
		m_sources   = { testFeed };
		m_publicKey = parsePublicKey(envValue("MUMBLE_UPDATE_TEST_PUBLIC_KEY"));
	} else {
		const QString cdn = QStringLiteral(MUMBLE_UPDATE_CDN_URL);
		if (!cdn.isEmpty()) {
			m_sources.append(QUrl(cdn + QLatin1String("/update-manifest.json")));
		}
		m_sources.append(QUrl(QLatin1String("https://github.com/") + QLatin1String(MUMBLE_UPDATE_REPOSITORY)
							  + QLatin1String("/releases/latest/download/update-manifest.json")));
		m_publicKey = parsePublicKey(QStringLiteral(MUMBLE_UPDATE_PUBLIC_KEY));
	}

	m_restartAction->setVisible(false);
	connect(m_restartAction, &QAction::triggered, this, &Updater::installNow);
	connect(&m_installWatcher, &QFutureWatcher< InstallResult >::finished, this, &Updater::installFinished);
	connect(&m_timer, &QTimer::timeout, this, &Updater::periodicCheck);
}

Updater::~Updater() {
	m_shuttingDown = true;
	if (m_reply) {
		m_reply->abort();
	}
}

void Updater::start() {
	m_capability = installCapability();
	if (!m_capability.canInstall) {
		qInfo("Updater: this build only points to the release page: %s", qPrintable(m_capability.reason));
	}
	loadState();
	if (!m_leftover.isEmpty()) {
		removeLeftover(m_leftover);
		// A game may still have a replaced overlay library open: try again at the next start.
		if (!QFileInfo::exists(m_leftover)) {
			m_leftover.clear();
		}
	}
	std::optional< PreparedUpdate > prepared = usablePrepared();
	const std::optional< ReleaseVersion > preparedVersion =
		prepared ? parseVersion(prepared->version) : std::optional< ReleaseVersion >();
	if (!preparedVersion || *preparedVersion <= *parseVersion(m_runningVersion)) {
		discardPrepared();
	}
	// Everything but the prepared download is left over from earlier runs.
	QDir cache(cacheDirectory());
	for (const QFileInfo &entry : cache.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (m_prepared && entry.absoluteFilePath() == QFileInfo(m_prepared->path).absoluteFilePath()) {
			continue;
		}
		if (entry.isDir()) {
			QDir(entry.absoluteFilePath()).removeRecursively();
		} else {
			QFile::remove(entry.absoluteFilePath());
		}
	}
	saveState();

	QTimer::singleShot(FIRST_CHECK_DELAY_MS, this, [this]() {
		if (Global::get().s.bUpdateCheck && isCheckDue(m_lastCheck, QDateTime::currentSecsSinceEpoch(), true)) {
			check(false);
		}
	});
	m_timer.start(WAKE_INTERVAL_MS);
}

void Updater::periodicCheck() {
	if (Global::get().s.bUpdateCheck && isCheckDue(m_lastCheck, QDateTime::currentSecsSinceEpoch(), false)) {
		check(false);
	}
}

void Updater::checkManually() {
	check(true);
}

void Updater::check(bool manual) {
	switch (m_phase) {
		case Phase::Checking:
		case Phase::Downloading:
		case Phase::Installing:
		case Phase::ReadyToInstall:
			if (manual) {
				showDialog(true);
			}
			return;
		default:
			break;
	}
	m_manualCheck = manual;
	m_errorText.clear();
	setPhase(Phase::Checking);
	if (manual) {
		showDialog(true);
	}
	if (m_publicKey.isEmpty() || m_platform.isEmpty()) {
		manifestFailed(static_cast< int >(m_sources.size()), QStringLiteral("no public key or unknown platform"));
		return;
	}
	fetchManifest(0);
}

void Updater::fetchManifest(int sourceIndex) {
	QNetworkRequest request(m_sources.at(sourceIndex));
	request.setRawHeader("Cache-Control", "no-cache");
	request.setHeader(QNetworkRequest::UserAgentHeader, QString(QLatin1String("Mumble/") + m_runningVersion));
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, m_testFeed.isValid()
																	   ? QNetworkRequest::SameOriginRedirectPolicy
																	   : QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setMaximumRedirectsAllowed(MAX_REDIRECTS);
	request.setTransferTimeout(MANIFEST_TIMEOUT_MS);

	m_manifestData.clear();
	QNetworkReply *reply = m_nam->get(request);
	m_reply              = reply;
	connect(reply, &QNetworkReply::readyRead, this, [this, reply]() {
		m_manifestData.append(reply->readAll());
		if (m_manifestData.size() > MAX_MANIFEST_BYTES) {
			reply->abort();
		}
	});
	connect(reply, &QNetworkReply::finished, this, [this, reply, sourceIndex]() {
		reply->deleteLater();
		if (!m_shuttingDown) {
			manifestFetched(sourceIndex);
		}
	});
}

void Updater::manifestFetched(int sourceIndex) {
	QNetworkReply *reply = m_reply;
	m_reply              = nullptr;
	m_manifestData.append(reply->readAll());
	const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (reply->error() != QNetworkReply::NoError || status != 200) {
		manifestFailed(sourceIndex, m_manifestData.size() > MAX_MANIFEST_BYTES
										? QStringLiteral("manifest too large")
										: QStringLiteral("HTTP %1, %2").arg(status).arg(reply->errorString()));
		return;
	}
	QString error;
	const std::optional< Manifest > manifest = openManifest(m_manifestData, m_publicKey, &error);
	if (!manifest) {
		manifestFailed(sourceIndex, error);
		return;
	}
	if (!m_testFeed.isValid()) {
		if (manifest->sequence < m_sequence) {
			manifestFailed(sourceIndex, QStringLiteral("manifest older than one accepted before"));
			return;
		}
		m_sequence = manifest->sequence;
	}
	m_lastCheck = QDateTime::currentSecsSinceEpoch();
	saveState();
	handleManifest(*manifest);
}

void Updater::manifestFailed(int sourceIndex, const QString &reason) {
	if (sourceIndex < m_sources.size()) {
		qWarning("Updater: %s: %s", qPrintable(m_sources.at(sourceIndex).toString()), qPrintable(reason));
	}
	if (sourceIndex + 1 < m_sources.size()) {
		fetchManifest(sourceIndex + 1);
		return;
	}
	m_errorText = reason;
	// A failed automatic check stays quiet; the next wake-up tries again.
	setPhase(m_manualCheck ? Phase::CheckFailed : Phase::Idle);
}

void Updater::handleManifest(const Manifest &manifest) {
	m_manifest = manifest;
	m_release  = offer(manifest, m_platform, m_arch, m_runningVersion, m_skippedVersion, m_manualCheck);
	if (!m_release) {
		discardPrepared();
		setPhase(m_manualCheck ? Phase::UpToDate : Phase::Idle);
		return;
	}
	if (m_prepared && m_prepared->version != m_release->version) {
		discardPrepared();
	}
	m_capability = installCapability();
	if (m_capability.canInstall && !updateFile(*m_release, m_runningVersion, true)) {
		m_capability = { false, tr("the new version has no update package for this copy") };
	}
	qInfo("Updater: Mumble %s is available", qPrintable(m_release->version));
	if (!m_manualCheck && m_capability.canInstall && Global::get().s.bUpdateAutoInstall
		&& m_release->version != m_failedVersion) {
		if (usablePrepared()) {
			becomeReady();
		} else {
			download(false);
		}
		return;
	}
	setPhase(Phase::Available);
	showDialog(m_manualCheck);
}

QString Updater::releaseNotes() const {
	if (!m_manifest || !m_release) {
		return QString();
	}
	QStringList parts;
	for (const ReleaseEntry &entry : releasesSince(*m_manifest, m_platform, m_runningVersion, m_release->version)) {
		parts.append(notesForPlatform(entry.notes, m_platform));
	}
	return parts.join(QLatin1String("\n\n---\n\n"));
}

void Updater::download(bool thenInstall) {
	m_installAfterDownload = thenInstall;
	m_errorText.clear();
	const UpdateFile *file = updateFile(*m_release, m_runningVersion, m_fullPackageVersion == m_release->version);
	m_asset                = file ? *file : UpdateFile();
	if (!file || !QDir().mkpath(cacheDirectory())) {
		downloadFailed(static_cast< int >(m_asset.urls.size()),
					   file ? QStringLiteral("cannot create the cache directory")
							: QStringLiteral("nothing to download"));
		return;
	}
	m_received = 0;
	setPhase(Phase::Downloading);
	downloadFrom(0);
}

void Updater::downloadFrom(int urlIndex) {
	const UpdateFile &file = m_asset;
	while (urlIndex < file.urls.size() && !isAcceptableAssetURL(file.urls.at(urlIndex), m_testFeed)) {
		qWarning("Updater: refusing %s", qPrintable(file.urls.at(urlIndex).toString()));
		++urlIndex;
	}
	if (urlIndex >= file.urls.size()) {
		downloadFailed(urlIndex, QStringLiteral("no usable download address"));
		return;
	}

	m_downloadFile.setFileName(QDir(cacheDirectory()).absoluteFilePath(file.name + QLatin1String(".part")));
	if (!m_downloadFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		downloadFailed(static_cast< int >(file.urls.size()), QStringLiteral("cannot write the download"));
		return;
	}
	m_downloadHash.reset();
	m_received = 0;

	QNetworkRequest request(file.urls.at(urlIndex));
	request.setHeader(QNetworkRequest::UserAgentHeader, QString(QLatin1String("Mumble/") + m_runningVersion));
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, m_testFeed.isValid()
																	   ? QNetworkRequest::SameOriginRedirectPolicy
																	   : QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setMaximumRedirectsAllowed(MAX_REDIRECTS);
	request.setTransferTimeout(DOWNLOAD_IDLE_TIMEOUT_MS);

	QNetworkReply *reply = m_nam->get(request);
	m_reply              = reply;
	connect(reply, &QNetworkReply::readyRead, this, [this, reply, size = file.size]() {
		const QByteArray chunk = reply->readAll();
		m_received += chunk.size();
		if (m_received > size || m_downloadFile.write(chunk) != chunk.size()) {
			reply->abort();
			return;
		}
		m_downloadHash.addData(chunk);
		emit changed();
	});
	connect(reply, &QNetworkReply::finished, this, [this, reply, urlIndex]() {
		reply->deleteLater();
		if (!m_shuttingDown) {
			downloadFinished(urlIndex);
		}
	});
}

void Updater::downloadFinished(int urlIndex) {
	QNetworkReply *reply   = m_reply;
	m_reply                = nullptr;
	const UpdateFile &file = m_asset;
	if (reply->error() == QNetworkReply::OperationCanceledError && m_phase != Phase::Downloading) {
		// cancelDownload()
		m_downloadFile.remove();
		return;
	}
	const QByteArray rest = reply->readAll();
	m_received += rest.size();
	if (m_received <= file.size && m_downloadFile.write(rest) == rest.size()) {
		m_downloadHash.addData(rest);
	}
	const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (reply->error() != QNetworkReply::NoError || status != 200) {
		downloadFailed(urlIndex, m_received > file.size
									 ? QStringLiteral("larger than announced")
									 : QStringLiteral("HTTP %1, %2").arg(status).arg(reply->errorString()));
		return;
	}
	if (m_received != file.size || m_downloadHash.result().toHex() != file.sha256) {
		downloadFailed(urlIndex, QStringLiteral("checksum mismatch"));
		return;
	}
	if (!m_downloadFile.flush()) {
		downloadFailed(urlIndex, QStringLiteral("cannot write the download"));
		return;
	}
	m_downloadFile.close();
	const QString path = QDir(cacheDirectory()).absoluteFilePath(file.name);
	QFile::remove(path);
	if (!QFile::rename(m_downloadFile.fileName(), path)) {
		downloadFailed(static_cast< int >(file.urls.size()), QStringLiteral("cannot move the download"));
		return;
	}
	downloadSucceeded(path);
}

void Updater::downloadFailed(int urlIndex, const QString &reason) {
	m_downloadFile.close();
	m_downloadFile.remove();
	const UpdateFile &file = m_asset;
	if (urlIndex < file.urls.size()) {
		qWarning("Updater: download from %s failed: %s", qPrintable(file.urls.at(urlIndex).toString()),
				 qPrintable(reason));
	}
	if (urlIndex + 1 < file.urls.size()) {
		downloadFrom(urlIndex + 1);
		return;
	}
	m_errorText = reason;
	if (m_installAfterDownload) {
		setPhase(Phase::InstallFailed);
		showDialog(true);
	} else {
		// The background download failed: offer the release the ordinary way.
		setPhase(Phase::Available);
		showDialog(false);
	}
}

void Updater::downloadSucceeded(const QString &path) {
	m_prepared = PreparedUpdate{ m_release->version, path, m_asset.sha256 };
	saveState();
	if (m_installAfterDownload) {
		startInstall();
	} else {
		becomeReady();
	}
}

void Updater::cancelDownload() {
	if (m_phase != Phase::Downloading || !m_reply) {
		return;
	}
	setPhase(Phase::Available);
	m_reply->abort();
}

void Updater::becomeReady() {
	setPhase(Phase::ReadyToInstall);
	m_restartAction->setText(tr("Restart to Update to %1").arg(m_release->version));
	m_restartAction->setVisible(true);
	if (Global::get().l) {
		Global::get().l->log(Log::Information,
							 tr("Mumble %1 has been downloaded and will be installed when you quit Mumble. To install "
								"it now, choose \"%2\" in the Help menu.")
								 .arg(m_release->version.toHtmlEscaped(), m_restartAction->text().toHtmlEscaped()));
	}
}

void Updater::installNow() {
	if (!m_release) {
		return;
	}
	if (!m_capability.canInstall) {
		openReleasePage();
		return;
	}
	switch (m_phase) {
		case Phase::Downloading:
			m_installAfterDownload = true;
			showDialog(true);
			return;
		case Phase::Installing:
		case Phase::Checking:
			return;
		default:
			break;
	}
	showDialog(true);
	if (usablePrepared()) {
		startInstall();
	} else {
		download(true);
	}
}

void Updater::startInstall() {
	m_restartAction->setVisible(false);
	setPhase(Phase::Installing);
	const PreparedUpdate prepared = *m_prepared;
	m_installWatcher.setFuture(QtConcurrent::run([prepared]() {
		if (sha256OfFile(prepared.path) != prepared.sha256) {
			return InstallResult{ false, QStringLiteral("the download changed since it was checked"), QString(),
								  false };
		}
		return install(prepared.path, prepared.version);
	}));
}

void Updater::installFinished() {
	const InstallResult result    = m_installWatcher.result();
	const PreparedUpdate prepared = *m_prepared;
	if (result.needsFullPackage && m_fullPackageVersion != prepared.version) {
		qInfo("Updater: %s, downloading the full package", qPrintable(result.error));
		m_fullPackageVersion = prepared.version;
		discardPrepared();
		download(true);
		return;
	}
	if (!result.succeeded) {
		qWarning("Updater: installing %s failed: %s", qPrintable(prepared.version), qPrintable(result.error));
		m_failedVersion = prepared.version;
		m_errorText     = result.error;
		if (!QFile::exists(prepared.path)) {
			m_prepared.reset();
		}
		saveState();
		setPhase(Phase::InstallFailed);
		showDialog(true);
		return;
	}
	m_leftover = result.leftover;
	// start() removes the downloaded file at the next launch.
	m_prepared.reset();
	saveState();

	QString error;
	if (!afterExit(prepared.path, true, &error)) {
		m_errorText = error;
		setPhase(Phase::InstallFailed);
		showDialog(true);
		return;
	}
	qInfo("Updater: installed %s, restarting", qPrintable(prepared.version));
	if (Global::get().mw) {
		Global::get().mw->forceQuit = true;
		Global::get().mw->close();
	}
}

void Updater::installOnQuit() {
	m_shuttingDown = true;
	if (m_reply) {
		m_reply->abort();
	}
	const std::optional< PreparedUpdate > prepared = usablePrepared();
	if (!Global::get().s.bUpdateCheck || !Global::get().s.bUpdateAutoInstall || !m_capability.canInstall || !prepared
		|| prepared->version == m_failedVersion || m_phase == Phase::Installing) {
		return;
	}
	qInfo("Updater: installing %s on quit", qPrintable(prepared->version));
	InstallResult result;
	if (sha256OfFile(prepared->path) != prepared->sha256) {
		result.error = QStringLiteral("the download changed since it was checked");
	} else {
		result = install(prepared->path, prepared->version);
	}
	QString error;
	if (result.succeeded && !afterExit(prepared->path, false, &error)) {
		result.succeeded = false;
		result.error     = error;
	}
	if (result.succeeded) {
		m_leftover = result.leftover;
		m_prepared.reset();
	} else if (result.needsFullPackage) {
		qInfo("Updater: %s, the full package will be downloaded", qPrintable(result.error));
		m_fullPackageVersion = prepared->version;
		discardPrepared();
		// Check again at the next launch, however soon that is, to download the full package.
		m_lastCheck = 0;
	} else {
		qWarning("Updater: installing %s failed: %s", qPrintable(prepared->version), qPrintable(result.error));
		m_failedVersion = prepared->version;
	}
	saveState();
}

void Updater::skipRelease() {
	if (!m_release) {
		return;
	}
	cancelDownload();
	m_skippedVersion = m_release->version;
	discardPrepared();
	m_restartAction->setVisible(false);
	saveState();
	setPhase(Phase::Idle);
}

void Updater::openReleasePage() {
	if (m_release && isAcceptablePageURL(m_release->pageURL, QStringLiteral(MUMBLE_UPDATE_REPOSITORY))) {
		QDesktopServices::openUrl(m_release->pageURL);
	}
}

void Updater::setPhase(Phase phase) {
	m_phase = phase;
	emit changed();
}

void Updater::showDialog(bool activate) {
	if (!m_dialog) {
		m_dialog = new UpdateDialog(this, Global::get().mw);
	}
	m_dialog->present(activate);
}

std::optional< Updater::PreparedUpdate > Updater::usablePrepared() const {
	if (!m_prepared || !QFileInfo(m_prepared->path).isFile()
		|| QFileInfo(m_prepared->path).absolutePath() != QDir(cacheDirectory()).absolutePath()
		|| (m_release && m_release->version != m_prepared->version)) {
		return std::nullopt;
	}
	return m_prepared;
}

void Updater::discardPrepared() {
	// The path comes from the state file: only delete files inside the cache directory.
	if (m_prepared && QFileInfo(m_prepared->path).absolutePath() == QDir(cacheDirectory()).absolutePath()) {
		QFile::remove(m_prepared->path);
	}
	if (m_prepared) {
		m_prepared.reset();
		saveState();
	}
}

QString Updater::cacheDirectory() const {
	return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
		.absoluteFilePath(QStringLiteral("Updates"));
}

void Updater::loadState() {
	QFile file(Global::get().qdBasePath.absoluteFilePath(STATE_FILE));
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const QJsonObject state    = QJsonDocument::fromJson(file.readAll()).object();
	m_sequence                 = static_cast< qint64 >(state.value(QLatin1String("sequence")).toDouble());
	m_lastCheck                = static_cast< qint64 >(state.value(QLatin1String("lastCheck")).toDouble());
	m_skippedVersion           = state.value(QLatin1String("skippedVersion")).toString();
	m_failedVersion            = state.value(QLatin1String("failedVersion")).toString();
	m_leftover                 = state.value(QLatin1String("leftover")).toString();
	m_fullPackageVersion       = state.value(QLatin1String("fullPackageVersion")).toString();
	const QJsonObject prepared = state.value(QLatin1String("prepared")).toObject();
	if (!prepared.isEmpty()) {
		m_prepared = PreparedUpdate{ prepared.value(QLatin1String("version")).toString(),
									 prepared.value(QLatin1String("path")).toString(),
									 prepared.value(QLatin1String("sha256")).toString().toLatin1() };
	}
}

void Updater::saveState() const {
	QJsonObject state;
	state.insert(QLatin1String("sequence"), static_cast< double >(m_sequence));
	state.insert(QLatin1String("lastCheck"), static_cast< double >(m_lastCheck));
	state.insert(QLatin1String("skippedVersion"), m_skippedVersion);
	state.insert(QLatin1String("failedVersion"), m_failedVersion);
	state.insert(QLatin1String("leftover"), m_leftover);
	state.insert(QLatin1String("fullPackageVersion"), m_fullPackageVersion);
	if (m_prepared) {
		QJsonObject prepared;
		prepared.insert(QLatin1String("version"), m_prepared->version);
		prepared.insert(QLatin1String("path"), m_prepared->path);
		prepared.insert(QLatin1String("sha256"), QString::fromLatin1(m_prepared->sha256));
		state.insert(QLatin1String("prepared"), prepared);
	}
	QSaveFile file(Global::get().qdBasePath.absoluteFilePath(STATE_FILE));
	if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(state).toJson()) < 0 || !file.commit()) {
		qWarning("Updater: cannot write %s", qPrintable(file.fileName()));
	}
}

} // namespace Updates
