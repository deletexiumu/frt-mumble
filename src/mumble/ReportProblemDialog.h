// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_REPORTPROBLEMDIALOG_H_
#define MUMBLE_MUMBLE_REPORTPROBLEMDIALOG_H_

#include <QtCore/QUrl>
#include <QtWidgets/QDialog>

class QAction;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

/// Packs the logs and opens a new issue on GitHub with the system already filled in.
class ReportProblemDialog : public QDialog {
private:
	Q_OBJECT
	Q_DISABLE_COPY(ReportProblemDialog)

public:
	/// @param debugLogAction The checkable action that turns the debug log on and off
	ReportProblemDialog(QAction *debugLogAction, QWidget *parent = nullptr);

	/// The page for a new issue with the fields of the bug report form filled in.
	static QUrl issueUrl(const QString &description, const QString &packageName);

	/// Opens the folder that contains the debug log, or the regular log while there is no debug log.
	static void openLogFolder();

private:
	QAction *m_debugLogAction;
	QLabel *m_status;
	QPushButton *m_toggle;
	QPlainTextEdit *m_description;
	QCheckBox *m_hideServers;

	void updateStatus();
	bool pack(const QString &path);
	void savePackage();
	void report();
};

#endif // MUMBLE_MUMBLE_REPORTPROBLEMDIALOG_H_
