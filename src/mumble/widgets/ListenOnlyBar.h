// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_LISTENONLYBAR_H_
#define MUMBLE_MUMBLE_WIDGETS_LISTENONLYBAR_H_

#include "BadgeRowList.h"
#include "ListenOnly.h"

#include <QtCore/QPoint>

/// Displays the users the local user listens only to, together with a button to hear everyone again
class ListenOnlyRow : public BadgeRow {
	Q_OBJECT
	Q_DISABLE_COPY(ListenOnlyRow)

public:
	ListenOnlyRow(const QString &names, const QString &detail, QWidget *parent = nullptr);

signals:
	void hearEveryoneRequested();
	/// @param pos The global position at which to open the menu
	void menuRequested(const QPoint &pos);
};

/// Permanently shows that the local user hears only a few users, as everyone else being silent could otherwise be
/// mistaken for a problem. The bar is hidden while everyone is heard.
class ListenOnlyBar : public BadgeRowList {
	Q_OBJECT
	Q_DISABLE_COPY(ListenOnlyBar)

public:
	explicit ListenOnlyBar(QWidget *parent = nullptr);

	void setPeople(const QList< ListenOnly::Person > &people);

signals:
	void hearEveryoneRequested();
	/// The menu is supposed to be opened from a queued connection, as the row can vanish while it is open
	void menuRequested(const QPoint &pos);

private:
	QList< ListenOnly::Person > m_people;
};

#endif
