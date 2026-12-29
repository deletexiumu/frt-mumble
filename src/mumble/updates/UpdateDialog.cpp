// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "UpdateDialog.h"

#include "Updater.h"

#include <QtCore/QLocale>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTextBrowser>
#include <QtWidgets/QVBoxLayout>

namespace Updates {

UpdateDialog::UpdateDialog(Updater *updater, QWidget *parent)
	: QDialog(parent), m_updater(updater), m_title(new QLabel(this)), m_detail(new QLabel(this)),
	  m_notes(new QTextBrowser(this)), m_progress(new QProgressBar(this)),
	  m_install(new QPushButton(tr("Install and Restart"), this)),
	  m_openPage(new QPushButton(tr("Open Download Page"), this)),
	  m_skip(new QPushButton(tr("Skip This Version"), this)), m_cancel(new QPushButton(tr("Cancel"), this)),
	  m_close(new QPushButton(tr("Later"), this)) {
	setWindowTitle(tr("Mumble Update"));
	setAttribute(Qt::WA_DeleteOnClose);

	QFont titleFont = m_title->font();
	titleFont.setBold(true);
	titleFont.setPointSizeF(titleFont.pointSizeF() * 1.2);
	m_title->setFont(titleFont);
	m_title->setWordWrap(true);
	m_detail->setWordWrap(true);
	m_notes->setOpenExternalLinks(true);
	m_notes->setMinimumSize(460, 260);

	auto *buttons = new QHBoxLayout();
	buttons->addWidget(m_skip);
	buttons->addStretch();
	buttons->addWidget(m_cancel);
	buttons->addWidget(m_close);
	buttons->addWidget(m_openPage);
	buttons->addWidget(m_install);

	auto *layout = new QVBoxLayout(this);
	layout->addWidget(m_title);
	layout->addWidget(m_detail);
	layout->addWidget(m_notes, 1);
	layout->addWidget(m_progress);
	layout->addLayout(buttons);

	connect(m_install, &QPushButton::clicked, m_updater, &Updater::installNow);
	connect(m_openPage, &QPushButton::clicked, m_updater, &Updater::openReleasePage);
	connect(m_skip, &QPushButton::clicked, this, [this]() {
		m_updater->skipRelease();
		close();
	});
	connect(m_cancel, &QPushButton::clicked, m_updater, &Updater::cancelDownload);
	connect(m_close, &QPushButton::clicked, this, &QDialog::close);
	connect(m_updater, &Updater::changed, this, &UpdateDialog::refresh);
	refresh();
}

void UpdateDialog::present(bool activate) {
	refresh();
	setAttribute(Qt::WA_ShowWithoutActivating, !activate);
	show();
	if (activate) {
		raise();
		activateWindow();
	}
}

void UpdateDialog::refresh() {
	using Phase                                     = Updater::Phase;
	const Phase phase                               = m_updater->phase();
	const std::optional< PlatformRelease > &release = m_updater->release();
	const bool canInstall                           = m_updater->capability().canInstall;
	const QString version                           = release ? release->version : QString();

	QString title;
	QString detail;
	bool showNotes    = false;
	bool showProgress = false;
	bool install      = false;
	bool openPage     = false;
	bool skip         = false;
	bool cancel       = false;
	QString closeText = tr("Close");

	switch (phase) {
		case Phase::Idle:
			close();
			return;
		case Phase::Checking:
			title        = tr("Checking for updates…");
			showProgress = true;
			m_progress->setRange(0, 0);
			break;
		case Phase::UpToDate:
			title  = tr("Mumble is up to date");
			detail = tr("You are running Mumble %1, the newest version.").arg(m_updater->runningVersion());
			break;
		case Phase::CheckFailed:
			title  = tr("Could not check for updates");
			detail = tr("Please check your internet connection and try again later. (%1)").arg(m_updater->errorText());
			break;
		case Phase::Available:
			title     = tr("Mumble %1 is available").arg(version);
			detail    = tr("You are running Mumble %1.").arg(m_updater->runningVersion());
			showNotes = true;
			skip      = true;
			closeText = tr("Later");
			if (canInstall) {
				install = true;
				detail += QLatin1Char(' ') + tr("Installing the update restarts Mumble.");
			} else {
				openPage = true;
				detail += QLatin1Char(' ')
						  + tr("This copy of Mumble cannot update itself (%1). Please download the new version.")
								.arg(m_updater->capability().reason);
			}
			break;
		case Phase::Downloading: {
			title              = tr("Downloading Mumble %1…").arg(version);
			showNotes          = true;
			showProgress       = true;
			cancel             = true;
			closeText          = tr("Hide");
			const qint64 total = release && release->installer() ? release->installer()->size : 0;
			const QLocale locale;
			detail = tr("%1 of %2")
						 .arg(locale.formattedDataSize(m_updater->receivedBytes()), locale.formattedDataSize(total));
			m_progress->setRange(0, 1000);
			m_progress->setValue(total > 0 ? static_cast< int >(m_updater->receivedBytes() * 1000 / total) : 0);
			break;
		}
		case Phase::ReadyToInstall:
			title     = tr("Mumble %1 is ready to install").arg(version);
			detail    = tr("It will be installed when you quit Mumble. Installing it now restarts Mumble.");
			showNotes = true;
			install   = true;
			closeText = tr("Later");
			break;
		case Phase::Installing:
			title        = tr("Installing Mumble %1…").arg(version);
			detail       = tr("Mumble restarts when the installation is done.");
			showProgress = true;
			m_progress->setRange(0, 0);
			closeText.clear();
			break;
		case Phase::InstallFailed:
			title    = tr("The update could not be installed");
			detail   = tr("%1. Please download the new version from the release page.").arg(m_updater->errorText());
			openPage = release.has_value();
			break;
	}

	m_title->setText(title);
	m_detail->setText(detail);
	m_detail->setVisible(!detail.isEmpty());
	if (showNotes && m_notes->property("version").toString() != version) {
		m_notes->setMarkdown(m_updater->releaseNotes());
		m_notes->setProperty("version", version);
	}
	m_notes->setVisible(showNotes);
	m_progress->setVisible(showProgress);
	m_install->setVisible(install);
	m_install->setDefault(install);
	m_openPage->setVisible(openPage);
	m_openPage->setDefault(openPage && !install);
	m_skip->setVisible(skip);
	m_cancel->setVisible(cancel);
	m_close->setVisible(!closeText.isEmpty());
	m_close->setText(closeText);
	if (phase != m_shownPhase) {
		m_shownPhase = phase;
		adjustSize();
	}
}

} // namespace Updates
