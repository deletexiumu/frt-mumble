// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_CHANNELSTATUSBAR_H_
#define MUMBLE_MUMBLE_WIDGETS_CHANNELSTATUSBAR_H_

#include "BadgeRowList.h"

#include <QtCore/QStringList>

class QMenu;

/// Displays a single channel together with the way in which the local user is related to it
class ChannelStatusRow : public BadgeRow {
	Q_OBJECT
	Q_DISABLE_COPY(ChannelStatusRow)

public:
	/// @param type How the local user is related to the channel
	/// @param name The name of the channel
	/// @param path The names of the channel's parents, separated by arrows and starting with the outermost one
	ChannelStatusRow(ChannelBadge::Type type, const QString &name, const QString &path, QWidget *parent = nullptr);

	/// Adds a button at the end of the row that opens the given menu
	void setFrequentChannelsMenu(QMenu *menu);

signals:
	void stopListeningRequested();
};

/// Permanently displays which channel the local user is in and which ones they are listening to
class ChannelStatusBar : public BadgeRowList {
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

private:
	static constexpr int MAX_VISIBLE_ROWS = 6;

	QList< Entry > m_entries;
	QMenu *m_frequentChannelsMenu = nullptr;

	void rebuild();
};

#endif
