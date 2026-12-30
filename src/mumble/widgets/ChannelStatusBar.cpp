// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ChannelStatusBar.h"

#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>

ChannelStatusRow::ChannelStatusRow(ChannelBadge::Type type, const QString &name, const QString &path, QWidget *parent)
	: BadgeRow(type, name, path, Qt::ElideLeft, parent) {
	setToolTip(path.isEmpty() ? name : path + QString::fromUtf8(" \u203a ") + name);
	setAccessibleDescription(tr("Shows the channel in the channel tree"));

	if (type == ChannelBadge::Listening) {
		QToolButton *button = addButton(QString::fromUtf8("\u2715"), true);
		button->setToolTip(tr("Stop listening to this channel"));
		button->setAccessibleName(tr("Stop listening to %1").arg(name));
		connect(button, &QToolButton::clicked, this, &ChannelStatusRow::stopListeningRequested);
	}
}

void ChannelStatusRow::setFrequentChannelsMenu(QMenu *menu) {
	QToolButton *button = addButton(tr("Frequent"), false);
	button->setMenu(menu);
	button->setPopupMode(QToolButton::InstantPopup);
	button->setToolTip(tr("Enter or listen to a channel you frequently use"));
	button->setAccessibleName(tr("Frequently used channels"));
}

bool ChannelStatusBar::Entry::operator==(const Entry &other) const {
	return type == other.type && channelID == other.channelID && name == other.name && path == other.path;
}

ChannelStatusBar::ChannelStatusBar(QWidget *parent) : BadgeRowList(MAX_VISIBLE_ROWS, parent) {
	setAccessibleName(tr("Your channels"));
}

void ChannelStatusBar::setEntries(const QList< Entry > &entries) {
	if (entries == m_entries) {
		return;
	}

	m_entries = entries;
	rebuild();
}

void ChannelStatusBar::setFrequentChannelsMenu(QMenu *menu) {
	m_frequentChannelsMenu = menu;
	rebuild();
}

void ChannelStatusBar::rebuild() {
	QList< BadgeRow * > rows;
	for (const Entry &entry : m_entries) {
		const unsigned int channelID = entry.channelID;

		ChannelStatusRow *row =
			new ChannelStatusRow(entry.type, entry.name, entry.path.join(QString::fromUtf8(" \u203a ")));
		connect(row, &ChannelStatusRow::clicked, this, [this, channelID]() { emit channelClicked(channelID); });
		connect(row, &ChannelStatusRow::stopListeningRequested, this,
				[this, channelID]() { emit stopListeningRequested(channelID); });
		if (entry.type == ChannelBadge::Current && m_frequentChannelsMenu) {
			row->setFrequentChannelsMenu(m_frequentChannelsMenu);
		}
		rows << row;
	}

	setRows(rows);
}
