// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_UPDATES_UPDATEDIALOG_H_
#define MUMBLE_MUMBLE_UPDATES_UPDATEDIALOG_H_

#include "Updater.h"

#include <QtWidgets/QDialog>

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace Updates {

/// Shows what the updater is doing: the result of a check, the release notes of a new version, the progress
/// of the download and installation, and the buttons that fit.
class UpdateDialog : public QDialog {
	Q_OBJECT
	Q_DISABLE_COPY(UpdateDialog)

public:
	UpdateDialog(Updater *updater, QWidget *parent);

	/// Shows the dialog. Without activate it does not take the focus (automatic checks while gaming).
	void present(bool activate);

private:
	void refresh();

	Updater *m_updater;
	QLabel *m_title;
	QLabel *m_detail;
	QTextBrowser *m_notes;
	QProgressBar *m_progress;
	QPushButton *m_install;
	QPushButton *m_openPage;
	QPushButton *m_skip;
	QPushButton *m_cancel;
	QPushButton *m_close;
	std::optional< Updater::Phase > m_shownPhase;
};

} // namespace Updates

#endif // MUMBLE_MUMBLE_UPDATES_UPDATEDIALOG_H_
