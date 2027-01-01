// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ListenOnlyBar.h"

#include <QtWidgets/QToolButton>

#include <algorithm>

ListenOnlyRow::ListenOnlyRow(const QString &names, const QString &detail, QWidget *parent)
	: BadgeRow(ChannelBadge::ListenOnly, names, detail, Qt::ElideRight, parent) {
	setToolTip(QString::fromLatin1("<b>%1</b><br />%2").arg(names.toHtmlEscaped(), detail.toHtmlEscaped()));
	setAccessibleDescription(detail);

	QToolButton *button = addButton(tr("Hear Everyone"), false);
	button->setToolTip(tr("Stop listening only to them"));
	connect(button, &QToolButton::clicked, this, &ListenOnlyRow::hearEveryoneRequested);
	connect(this, &ListenOnlyRow::clicked, this, [this]() { emit menuRequested(mapToGlobal(rect().bottomLeft())); });
}

ListenOnlyBar::ListenOnlyBar(QWidget *parent) : BadgeRowList(1, parent) {
	setAccessibleName(tr("Users you listen only to"));
}

void ListenOnlyBar::setPeople(const QList< ListenOnly::Person > &people) {
	if (people == m_people) {
		return;
	}
	m_people = people;

	if (people.isEmpty()) {
		setRows({});
		return;
	}

	QStringList names;
	for (const ListenOnly::Person &person : people) {
		names << (person.online ? person.name : tr("%1 (not here)").arg(person.name));
	}
	const bool anyoneOnline =
		std::any_of(people.cbegin(), people.cend(), [](const ListenOnly::Person &person) { return person.online; });
	const QString detail =
		anyoneOnline ? tr("Everyone else is muted") : tr("None of them is on the server, so you hear everyone");

	ListenOnlyRow *row = new ListenOnlyRow(names.join(QLatin1String(", ")), detail);
	connect(row, &ListenOnlyRow::hearEveryoneRequested, this, &ListenOnlyBar::hearEveryoneRequested);
	connect(row, &ListenOnlyRow::menuRequested, this, &ListenOnlyBar::menuRequested);
	setRows({ row });
}
