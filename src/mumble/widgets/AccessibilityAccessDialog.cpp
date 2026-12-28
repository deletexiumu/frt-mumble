// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "AccessibilityAccessDialog.h"
#include "Global.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QDrag>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFileIconProvider>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <ApplicationServices/ApplicationServices.h>

#include <chrono>

/// The icon of the running application, which can be dragged like the application's icon in the Finder
class ApplicationIcon : public QLabel {
public:
	explicit ApplicationIcon(QWidget *parent)
		: QLabel(parent),
		  m_bundlePath(QDir::cleanPath(QCoreApplication::applicationDirPath() + QLatin1String("/../.."))) {
		setPixmap(QFileIconProvider().icon(QFileInfo(m_bundlePath)).pixmap(ICON_SIZE, ICON_SIZE));
		setAlignment(Qt::AlignCenter);
		setCursor(Qt::OpenHandCursor);
	}

protected:
	void mousePressEvent(QMouseEvent *event) override { m_pressPosition = event->pos(); }

	void mouseMoveEvent(QMouseEvent *event) override {
		if (!(event->buttons() & Qt::LeftButton)
			|| (event->pos() - m_pressPosition).manhattanLength() < QApplication::startDragDistance()) {
			return;
		}

		QMimeData *data = new QMimeData();
		data->setUrls({ QUrl::fromLocalFile(m_bundlePath) });

		QDrag *drag = new QDrag(this);
		drag->setMimeData(data);
		drag->setPixmap(pixmap());
		drag->setHotSpot(QPoint(ICON_SIZE / 2, ICON_SIZE / 2));
		drag->exec(Qt::CopyAction);
	}

private:
	static constexpr int ICON_SIZE = 72;

	const QString m_bundlePath;
	QPoint m_pressPosition;
};

AccessibilityAccessDialog::AccessibilityAccessDialog(QWidget *parent) : QDialog(parent) {
	setWindowTitle(tr("Allow Mumble to receive shortcuts"));
	// The icon has to remain reachable while the System Settings are open
	setWindowFlag(Qt::WindowStaysOnTopHint);

	QLabel *explanation = new QLabel(
		tr("<p><b>Push-to-talk and other shortcuts don't work yet, because macOS has to allow Mumble to receive "
		   "them.</b></p>"
		   "<p>Open the System Settings, drag the icon below into the list and make sure that Mumble is switched on. "
		   "This window closes as soon as it worked.</p>"
		   "<p>If there already is a Mumble on the list, remove it first.</p>"),
		this);
	explanation->setWordWrap(true);

	ApplicationIcon *icon = new ApplicationIcon(this);
	icon->setAccessibleName(tr("Mumble application, drag into the list in the System Settings"));

	QLabel *iconHint = new QLabel(tr("Drag me into the list"), this);
	iconHint->setAlignment(Qt::AlignCenter);

	m_dontAskAgain = new QCheckBox(tr("Don't ask again"), this);

	QDialogButtonBox *buttons = new QDialogButtonBox(this);
	QPushButton *open         = buttons->addButton(tr("Open System Settings"), QDialogButtonBox::ActionRole);
	open->setDefault(true);
	buttons->addButton(tr("Not Now"), QDialogButtonBox::RejectRole);
	connect(open, &QPushButton::clicked, this, &AccessibilityAccessDialog::openSystemSettings);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	QVBoxLayout *layout = new QVBoxLayout(this);
	layout->addWidget(explanation);
	layout->addSpacing(8);
	layout->addWidget(icon);
	layout->addWidget(iconHint);
	layout->addSpacing(8);
	layout->addWidget(m_dontAskAgain);
	layout->addWidget(buttons);
	setMinimumWidth(440);

	QTimer *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this]() {
		if (hasAccess()) {
			accept();
		}
	});
	timer->start(std::chrono::seconds(1));
}

bool AccessibilityAccessDialog::hasAccess() {
	return AXIsProcessTrusted();
}

bool AccessibilityAccessDialog::shouldAsk() {
	const Settings &s = Global::get().s;

	return s.bShortcutEnable && !s.qlShortcuts.isEmpty() && !s.bSuppressMacEventTapWarning && !hasAccess();
}

void AccessibilityAccessDialog::done(int result) {
	if (m_dontAskAgain->isChecked()) {
		Global::get().s.bSuppressMacEventTapWarning = true;
	}

	QDialog::done(result);
}

void AccessibilityAccessDialog::openSystemSettings() {
	QDesktopServices::openUrl(
		QUrl(QLatin1String("x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")));
}
