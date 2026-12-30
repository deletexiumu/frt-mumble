// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "AnnouncementPane.h"

#include "CustomElements.h"
#include "Log.h"

#include <QtCore/QEvent>
#include <QtGui/QAbstractTextDocumentLayout>
#include <QtWidgets/QApplication>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

AnnouncementPane::AnnouncementPane(QWidget *parent) : QWidget(parent) {
	m_header            = new QToolButton(this);
	const QString title = tr("Server announcement");

	// The space keeps the text apart from the arrow, which is drawn over the whole width that is reserved for it on
	// macOS
	m_header->setText(QLatin1Char(' ') + title);
	m_header->setAccessibleName(title);
	m_header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	m_header->setIconSize(QSize(m_header->fontMetrics().xHeight(), m_header->fontMetrics().xHeight()));
	m_header->setAutoRaise(true);
	m_header->setCheckable(true);
	m_header->setFocusPolicy(Qt::TabFocus);
	m_header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	m_text = new LogTextBrowser(this);
	m_text->setDocument(new LogDocument(m_text));
	m_text->document()->setDefaultStyleSheet(qApp->styleSheet());
	m_text->setFrameStyle(QFrame::NoFrame);
	m_text->setOpenLinks(false);
	m_text->setAccessibleName(title);

	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

	QVBoxLayout *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(m_header);
	layout->addWidget(m_text);

	connect(m_header, &QToolButton::clicked, this, [this](bool expanded) {
		setExpanded(expanded);
		if (!expanded) {
			emit collapsedByUser();
		}
	});
	connect(m_text->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
			&AnnouncementPane::updateHeight);
	parent->installEventFilter(this);

	hide();
}

void AnnouncementPane::setAnnouncement(const QString &html, bool expanded) {
	m_html = html;
	m_text->clear();
	if (!html.isEmpty()) {
		QTextCursor cursor(m_text->document());
		Log::validHtml(html, &cursor);
		m_text->moveCursor(QTextCursor::Start);
	}
	setExpanded(expanded);
	setVisible(!html.isEmpty());
}

void AnnouncementPane::updateStyleSheet() {
	m_text->document()->setDefaultStyleSheet(qApp->styleSheet());
	if (!m_html.isEmpty()) {
		setAnnouncement(m_html, m_header->isChecked());
	}
}

LogTextBrowser *AnnouncementPane::textBrowser() const {
	return m_text;
}

bool AnnouncementPane::eventFilter(QObject *watched, QEvent *event) {
	if (watched == parent() && event->type() == QEvent::Resize) {
		updateHeight();
	}

	return QWidget::eventFilter(watched, event);
}

void AnnouncementPane::setExpanded(bool expanded) {
	m_header->setChecked(expanded);
	m_header->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
	m_text->setVisible(expanded);
	updateHeight();
}

void AnnouncementPane::updateHeight() {
	const int contentHeight = static_cast< int >(std::ceil(m_text->document()->size().height()));
	const int maxHeight     = static_cast< int >(parentWidget()->height() * MAX_HEIGHT_RATIO);

	m_text->setFixedHeight(std::min(contentHeight, maxHeight));
}
