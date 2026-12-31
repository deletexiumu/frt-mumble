// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ReportProblemDialog.h"

#include "Branding.h"
#include "DebugLog.h"
#include "LogPackage.h"
#include "Version.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QSysInfo>
#include <QtGui/QAction>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace {

/// GitHub refuses very long addresses; the description is only a start that the user can extend on the page.
constexpr int MAX_DESCRIPTION_IN_URL = 600;
constexpr int MAX_TITLE_LENGTH       = 60;

void revealFile(const QString &path) {
#if defined(Q_OS_MACOS)
	if (QProcess::startDetached(QStringLiteral("open"), { QStringLiteral("-R"), path })) {
		return;
	}
#elif defined(Q_OS_WIN)
	if (QProcess::startDetached(QStringLiteral("explorer.exe"),
								{ QStringLiteral("/select,"), QDir::toNativeSeparators(path) })) {
		return;
	}
#endif
	QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

} // namespace

ReportProblemDialog::ReportProblemDialog(QAction *debugLogAction, QWidget *parent)
	: QDialog(parent), m_debugLogAction(debugLogAction) {
	setWindowTitle(tr("Report a Problem"));
	setAttribute(Qt::WA_DeleteOnClose);

	auto *layout = new QVBoxLayout(this);

	auto *intro = new QLabel(tr("If something goes wrong, turn on the debug log, make the problem happen again and "
								"then pack the logs here. You can attach the package to a new issue on GitHub or send "
								"it to someone who helps you."),
							 this);
	intro->setWordWrap(true);
	layout->addWidget(intro);

	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(m_status);

	m_toggle = new QPushButton(this);
	connect(m_toggle, &QPushButton::clicked, this, [this]() { m_debugLogAction->trigger(); });
	connect(m_debugLogAction, &QAction::toggled, this, &ReportProblemDialog::updateStatus);
	auto *toggleRow = new QHBoxLayout();
	toggleRow->addWidget(m_toggle);
	auto *openFolder = new QPushButton(tr("Open Log Folder"), this);
	connect(openFolder, &QPushButton::clicked, this, &ReportProblemDialog::openLogFolder);
	toggleRow->addWidget(openFolder);
	toggleRow->addStretch();
	layout->addLayout(toggleRow);

	auto *descriptionLabel = new QLabel(tr("What happened? When was it, and what did you do before?"), this);
	descriptionLabel->setWordWrap(true);
	layout->addWidget(descriptionLabel);
	m_description = new QPlainTextEdit(this);
	descriptionLabel->setBuddy(m_description);
	layout->addWidget(m_description, 1);

	m_hideServers = new QCheckBox(tr("Hide server addresses and IP addresses"), this);
	m_hideServers->setChecked(true);
	layout->addWidget(m_hideServers);

	auto *warning = new QLabel(tr("Issues on GitHub are public. The package contains channel and user names, but no "
								  "passwords, certificates or API keys."),
							   this);
	warning->setWordWrap(true);
	layout->addWidget(warning);

	auto *buttons             = new QDialogButtonBox(QDialogButtonBox::Close, this);
	QPushButton *reportButton = buttons->addButton(tr("Pack and Report on GitHub"), QDialogButtonBox::AcceptRole);
	QPushButton *saveButton   = buttons->addButton(tr("Save Package..."), QDialogButtonBox::ActionRole);
	reportButton->setDefault(true);
	connect(reportButton, &QPushButton::clicked, this, &ReportProblemDialog::report);
	connect(saveButton, &QPushButton::clicked, this, &ReportProblemDialog::savePackage);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	updateStatus();
	resize(520, 440);
}

void ReportProblemDialog::updateStatus() {
	if (DebugLog::enabled()) {
		m_status->setText(
			tr("The debug log is on. It is saved in %1.").arg(QDir::toNativeSeparators(DebugLog::directory())));
		m_toggle->setText(tr("Turn Off Debug Log"));
	} else {
		m_status->setText(tr("The debug log is off. Only the regular log is recorded."));
		m_toggle->setText(tr("Turn On Debug Log"));
	}
}

bool ReportProblemDialog::pack(const QString &path) {
	LogPackage::Options options;
	options.description = m_description->toPlainText();
	options.hideServers = m_hideServers->isChecked();

	QString error;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const bool ok = LogPackage::create(path, options, error);
	QApplication::restoreOverrideCursor();

	if (!ok) {
		QMessageBox::warning(this, windowTitle(), tr("The log package could not be saved: %1").arg(error));
	}
	return ok;
}

void ReportProblemDialog::savePackage() {
	const QString path =
		QFileDialog::getSaveFileName(this, tr("Save Log Package"), LogPackage::defaultPath(), tr("Zip files (*.zip)"));
	if (path.isEmpty() || !pack(path)) {
		return;
	}
	revealFile(path);
}

void ReportProblemDialog::report() {
	const QString path = LogPackage::defaultPath();
	if (!pack(path)) {
		return;
	}
	revealFile(path);
	QDesktopServices::openUrl(issueUrl(m_description->toPlainText(), QFileInfo(path).fileName()));
	QMessageBox::information(this, windowTitle(),
							 tr("The log package was saved as %1 and is selected in the file manager. Your browser "
								"shows a new issue now: drag the file into the field \"Log package\", check the text "
								"and submit it.")
								 .arg(QDir::toNativeSeparators(path)));
}

QUrl ReportProblemDialog::issueUrl(const QString &description, const QString &packageName) {
	const QString text = description.trimmed();
	QString title      = text.section(QLatin1Char('\n'), 0, 0).trimmed();
	if (title.size() > MAX_TITLE_LENGTH) {
		title = title.left(MAX_TITLE_LENGTH) + QStringLiteral("...");
	}

	QStringList query;
	auto add = [&query](const char *field, const QString &value) {
		// '+' must be encoded, or GitHub reads it as a space
		query << QLatin1String(field) + QLatin1Char('=') + QString::fromLatin1(QUrl::toPercentEncoding(value));
	};
	add("template", QStringLiteral("bug_report.yml"));
	if (!title.isEmpty()) {
		add("title", title);
	}
	if (!text.isEmpty()) {
		add("description", text.left(MAX_DESCRIPTION_IN_URL));
	}
	add("version", QStringLiteral("%1 %2 (%3, %4)")
					   .arg(Branding::name(), Version::getRelease(), QSysInfo::prettyProductName(),
							QSysInfo::currentCpuArchitecture()));
#if defined(Q_OS_MACOS)
	add("os", QStringLiteral("macOS"));
#elif defined(Q_OS_WIN)
	add("os", QStringLiteral("Windows"));
#endif
	if (!packageName.isEmpty()) {
		add("logs", tr("Drag %1 here.").arg(packageName));
	}

	QUrl url(QStringLiteral("https://github.com/" MUMBLE_UPDATE_REPOSITORY "/issues/new"));
	url.setQuery(query.join(QLatin1Char('&')), QUrl::StrictMode);
	return url;
}

void ReportProblemDialog::openLogFolder() {
	const QString debugFolder = DebugLog::directory();
	const QString folder =
		QDir(debugFolder).exists() ? debugFolder : QFileInfo(DebugLog::regularLogPath()).absolutePath();
	QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
