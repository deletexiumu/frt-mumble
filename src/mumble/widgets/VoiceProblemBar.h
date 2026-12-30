// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_VOICEPROBLEMBAR_H_
#define MUMBLE_MUMBLE_WIDGETS_VOICEPROBLEMBAR_H_

#include "BadgeRowList.h"

#include <QtCore/QPoint>
#include <QtCore/QStringList>

/// Displays a single user whose audio has a problem
class VoiceProblemRow : public BadgeRow {
	Q_OBJECT
	Q_DISABLE_COPY(VoiceProblemRow)

public:
	VoiceProblemRow(ChannelBadge::Types problems, const QString &name, const QString &detail,
					QWidget *parent = nullptr);

signals:
	/// @param pos The global position at which to open the menu
	void muteMenuRequested(const QPoint &pos);
};

/// Displays all users who are muted for a while in a single row, as they don't need any attention
class TemporaryMutesRow : public BadgeRow {
	Q_OBJECT
	Q_DISABLE_COPY(TemporaryMutesRow)

public:
	explicit TemporaryMutesRow(const QStringList &names, QWidget *parent = nullptr);

signals:
	/// @param pos The global position at which to open the menu
	void unmuteMenuRequested(const QPoint &pos);
};

/// Lists the users whose audio has a problem, so that they don't have to be searched for in a channel with hundreds of
/// users. The bar is hidden while there are none.
class VoiceProblemBar : public BadgeRowList {
	Q_OBJECT
	Q_DISABLE_COPY(VoiceProblemBar)

public:
	struct Entry {
		unsigned int session;
		ChannelBadge::Types problems;
		QString name;
		QString detail;

		bool operator==(const Entry &other) const;
	};

	explicit VoiceProblemBar(QWidget *parent = nullptr);

	/// Sets the users to be displayed. Users that weren't displayed before are put above the others: as the bar grows
	/// upwards, the other rows stay where they are.
	///
	/// @param mutedNames The names of the users who are muted for a while
	void setUsers(const QList< Entry > &problems, const QStringList &mutedNames);

signals:
	void userClicked(unsigned int session);
	/// The menus are supposed to be opened from a queued connection, as rows can vanish while a menu is open
	void userMenuRequested(unsigned int session, const QPoint &pos);
	void muteMenuRequested(unsigned int session, const QPoint &pos);
	void unmuteMenuRequested(const QPoint &pos);

private:
	static constexpr int MAX_VISIBLE_ROWS = 5;

	QList< Entry > m_problems;
	QStringList m_mutedNames;

	void rebuild();
};

#endif
