// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_ACCESSIBILITYACCESSDIALOG_H_
#define MUMBLE_MUMBLE_WIDGETS_ACCESSIBILITYACCESSDIALOG_H_

#include <QtWidgets/QDialog>

class QCheckBox;

/// Asks the user to grant Mumble the accessibility access that macOS requires for receiving global shortcuts.
/// The dialog closes on its own as soon as access has been granted.
class AccessibilityAccessDialog : public QDialog {
	Q_OBJECT
	Q_DISABLE_COPY(AccessibilityAccessDialog)

public:
	explicit AccessibilityAccessDialog(QWidget *parent);

	/// @returns Whether macOS lets Mumble receive global shortcuts
	static bool hasAccess();

	/// @returns Whether the user wants to use shortcuts that don't work due to the missing access
	static bool shouldAsk();

	void done(int result) override;

private:
	QCheckBox *m_dontAskAgain;

	static void openSystemSettings();
};

#endif
