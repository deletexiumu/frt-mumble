// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_CHANNELSTATUSBAR_H_
#define MUMBLE_MUMBLE_WIDGETS_CHANNELSTATUSBAR_H_

#include "ChannelBadge.h"

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QScrollArea>

class QMenu;
class QToolButton;

/// Displays a single channel together with the way in which the local user is related to it
class ChannelStatusRow : public QAbstractButton {
	Q_OBJECT
	Q_DISABLE_COPY(ChannelStatusRow)

public:
	/// @param type How the local user is related to the channel
	/// @param name The name of the channel
	/// @param path The names of the channel's parents, starting with the outermost one
	ChannelStatusRow(ChannelBadge::Type type, const QString &name, const QStringList &path, QWidget *parent = nullptr);

	QSize sizeHint() const override;

	/// Adds a button at the end of the row that opens the given menu
	void setFrequentChannelsMenu(QMenu *menu);

signals:
	void stopListeningRequested();

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	const ChannelBadge::Type m_type;
	const QString m_path;
	/// The button at the end of the row, if any
	QToolButton *m_button = nullptr;

	/// @returns The width of the button at the end of the row
	int buttonWidth() const;
};

/// Permanently displays which channel the local user is in and which ones they are listening to
class ChannelStatusBar : public QScrollArea {
	Q_OBJECT
	Q_DISABLE_COPY(ChannelStatusBar)

public:
	struct Entry {
		ChannelBadge::Type type;
		unsigned int channelID;
		QString name;
		QStringList path;

		bool operator==(const Entry &other) const;
	};

	explicit ChannelStatusBar(QWidget *parent = nullptr);

	/// Sets the channels to be displayed. If there are none, the bar is hidden.
	void setEntries(const QList< Entry > &entries);
	/// Sets the menu that offers the channels the local user frequently uses
	void setFrequentChannelsMenu(QMenu *menu);

signals:
	void channelClicked(unsigned int channelID);
	void stopListeningRequested(unsigned int channelID);

protected:
	void changeEvent(QEvent *event) override;

private:
	/// The number of rows after which the bar starts to scroll instead of growing any further
	static constexpr int MAX_VISIBLE_ROWS = 6;

	QList< Entry > m_entries;
	QMenu *m_frequentChannelsMenu = nullptr;

	void rebuild();
};

#endif
