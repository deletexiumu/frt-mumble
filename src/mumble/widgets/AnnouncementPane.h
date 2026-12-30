// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_ANNOUNCEMENTPANE_H_
#define MUMBLE_MUMBLE_WIDGETS_ANNOUNCEMENTPANE_H_

#include <QtWidgets/QWidget>

class LogTextBrowser;
class QToolButton;

/// Permanently displays an announcement below a header that allows to collapse it
class AnnouncementPane : public QWidget {
	Q_OBJECT
	Q_DISABLE_COPY(AnnouncementPane)

public:
	/// @param parent The widget whose height determines how much space the announcement may occupy at most
	explicit AnnouncementPane(QWidget *parent);

	/// Sets the announcement to be displayed. If it is empty, the entire pane is hidden.
	///
	void setAnnouncement(const QString &html, bool expanded);

	/// Displays the announcement again with the style sheet of the current theme
	void updateStyleSheet();

	LogTextBrowser *textBrowser() const;

	bool eventFilter(QObject *watched, QEvent *event) override;

signals:
	void collapsedByUser();

private:
	/// The maximum share of the parent's height that the announcement may occupy
	static constexpr double MAX_HEIGHT_RATIO = 0.4;

	QToolButton *m_header;
	LogTextBrowser *m_text;
	QString m_html;

	void setExpanded(bool expanded);
	void updateHeight();
};

#endif
