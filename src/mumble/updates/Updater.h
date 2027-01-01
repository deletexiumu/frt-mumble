// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// Checks for, downloads and installs client updates (docs/dev/updates.md).
//
// - Automatic checks run 10 s after the start (if the last check is at least an hour old) and then once a
//   day; the timer wakes up every hour. "Help > Check for Updates" and its toolbar button check right away.
// - The manifest sources are tried in order (the CDN, then GitHub). A source fails on a network error, a
//   bad signature, a malformed manifest or a sequence older than one accepted before.
// - With automatic installation on, a newer release is downloaded in the background and installed when
//   Mumble quits; "Help > Restart to Update" installs it right away. A restart drops the voice
//   connection, so there is no install on idle. Otherwise the update dialog offers the release.
// - Builds that cannot replace themselves (see UpdateInstaller.h) only point to the release page.
// - A version whose installation failed is not installed automatically again.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATER_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATER_H_

#include "UpdateInstaller.h"
#include "UpdateManifest.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QFutureWatcher>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>

#include <optional>

class QAction;
class QNetworkAccessManager;
class QNetworkReply;

namespace Updates {

class UpdateDialog;

class Updater : public QObject {
	Q_OBJECT
	Q_DISABLE_COPY(Updater)

public:
	enum class Phase {
		Idle,
		Checking,
		UpToDate,
		CheckFailed,
		Available,
		Downloading,
		ReadyToInstall,
		Installing,
		InstallFailed,
	};

	explicit Updater(QObject *parent = nullptr);
	~Updater() override;

	/// Starts the automatic checks and removes what an earlier install left behind.
	void start();

	/// The action "Restart to Update to <version>"; only visible while an update waits to be installed.
	QAction *restartAction() const { return m_restartAction; }

	/// Installs a downloaded update when Mumble quits, without restarting it. Blocks for at most a few
	/// seconds. Only with automatic installation on.
	void installOnQuit();

	Phase phase() const { return m_phase; }
	const std::optional< PlatformRelease > &release() const { return m_release; }
	const Capability &capability() const { return m_capability; }
	QString runningVersion() const { return m_runningVersion; }
	/// The notes of all releases since the running one, Markdown.
	QString releaseNotes() const;
	QString errorText() const { return m_errorText; }
	qint64 receivedBytes() const { return m_received; }
	/// The size of the file being downloaded.
	qint64 downloadSize() const { return m_asset.size; }

public slots:
	/// Checks now and shows the dialog with the result.
	void checkManually();
	/// Downloads (unless done already), installs and restarts.
	void installNow();
	void cancelDownload();
	void skipRelease();
	void openReleasePage();

signals:
	void changed();

private:
	struct PreparedUpdate {
		QString version;
		QString path;
		QByteArray sha256;
	};

	void check(bool manual);
	void fetchManifest(int sourceIndex);
	void manifestFetched(int sourceIndex);
	void manifestFailed(int sourceIndex, const QString &reason);
	void handleManifest(const Manifest &manifest);

	void download(bool thenInstall);
	void downloadFrom(int urlIndex);
	void downloadFinished(int urlIndex);
	void downloadFailed(int urlIndex, const QString &reason);
	void downloadSucceeded(const QString &path);

	void startInstall();
	void installFinished();
	void becomeReady();

	void setPhase(Phase phase);
	void showDialog(bool activate);
	void periodicCheck();

	std::optional< PreparedUpdate > usablePrepared() const;
	void discardPrepared();
	QString cacheDirectory() const;

	void loadState();
	void saveState() const;

	QNetworkAccessManager *m_nam;
	QTimer m_timer;
	QAction *m_restartAction;
	QPointer< UpdateDialog > m_dialog;

	QList< QUrl > m_sources;
	QByteArray m_publicKey;
	/// Set when MUMBLE_UPDATE_FEED_URL points to a test feed.
	QUrl m_testFeed;
	QString m_runningVersion;
	QString m_platform;
	QString m_arch;
	Capability m_capability;

	Phase m_phase               = Phase::Idle;
	bool m_manualCheck          = false;
	bool m_installAfterDownload = false;
	bool m_shuttingDown         = false;
	std::optional< PlatformRelease > m_release;
	std::optional< Manifest > m_manifest;
	QString m_errorText;

	/// The file to download: the installer or an update package.
	UpdateFile m_asset;
	QPointer< QNetworkReply > m_reply;
	QByteArray m_manifestData;
	QFile m_downloadFile;
	QCryptographicHash m_downloadHash;
	qint64 m_received = 0;
	QFutureWatcher< InstallResult > m_installWatcher;

	// Persisted in update_state.json.
	qint64 m_sequence  = 0;
	qint64 m_lastCheck = 0;
	QString m_skippedVersion;
	QString m_failedVersion;
	QString m_leftover;
	/// A version whose delta package did not fit the installed files.
	QString m_fullPackageVersion;
	std::optional< PreparedUpdate > m_prepared;
};

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATER_H_
