// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "VoiceProblemBar.h"

#include <QtWidgets/QToolButton>

#include <algorithm>

VoiceProblemRow::VoiceProblemRow(ChannelBadge::Types problems, const QString &name, const QString &detail,
								 QWidget *parent)
	: BadgeRow(problems, name, detail, Qt::ElideRight, parent) {
	setToolTip(QString::fromLatin1("<b>%1</b><br />%2<br />%3")
				   .arg(name.toHtmlEscaped(), detail.toHtmlEscaped(),
						tr("Click to show them in the channel tree.").toHtmlEscaped()));
	setAccessibleDescription(detail);
	setContextMenuPolicy(Qt::CustomContextMenu);

	QToolButton *button = addButton(tr("Mute..."), false);
	button->setToolTip(tr("Mute them for a while"));
	button->setAccessibleName(tr("Mute %1 for a while").arg(name));
	connect(button, &QToolButton::clicked, this,
			[this, button]() { emit muteMenuRequested(button->mapToGlobal(button->rect().bottomLeft())); });
}

TemporaryMutesRow::TemporaryMutesRow(const QStringList &names, QWidget *parent)
	: BadgeRow(ChannelBadge::TemporarilyMuted, names.join(QLatin1String(", ")), QString(), Qt::ElideRight, parent) {
	setAccessibleDescription(tr("Unmute them before the time is over"));

	QToolButton *button = addButton(tr("Unmute..."), false);
	button->setToolTip(tr("Unmute them before the time is over"));
	const auto requestMenu = [this, button]() {
		emit unmuteMenuRequested(button->mapToGlobal(button->rect().bottomLeft()));
	};
	connect(button, &QToolButton::clicked, this, requestMenu);
	connect(this, &TemporaryMutesRow::clicked, this, requestMenu);
}

bool VoiceProblemBar::Entry::operator==(const Entry &other) const {
	return session == other.session && problems == other.problems && name == other.name && detail == other.detail;
}

VoiceProblemBar::VoiceProblemBar(QWidget *parent) : BadgeRowList(MAX_VISIBLE_ROWS, parent) {
	setAccessibleName(tr("Users with audio problems"));
}

void VoiceProblemBar::setUsers(const QList< Entry > &problems, const QStringList &mutedNames) {
	const auto previousPosition = [this](const Entry &entry) {
		const auto it = std::find_if(m_problems.cbegin(), m_problems.cend(),
									 [&entry](const Entry &previous) { return previous.session == entry.session; });
		return it == m_problems.cend() ? -1 : static_cast< int >(it - m_problems.cbegin());
	};

	QList< Entry > sorted = problems;
	std::stable_sort(sorted.begin(), sorted.end(), [&previousPosition](const Entry &lhs, const Entry &rhs) {
		return previousPosition(lhs) < previousPosition(rhs);
	});

	if (sorted == m_problems && mutedNames == m_mutedNames) {
		return;
	}

	m_problems   = sorted;
	m_mutedNames = mutedNames;
	rebuild();
}

void VoiceProblemBar::rebuild() {
	QList< BadgeRow * > rows;
	for (const Entry &entry : m_problems) {
		const unsigned int session = entry.session;

		VoiceProblemRow *row = new VoiceProblemRow(entry.problems, entry.name, entry.detail);
		connect(row, &VoiceProblemRow::clicked, this, [this, session]() { emit userClicked(session); });
		connect(row, &VoiceProblemRow::customContextMenuRequested, this,
				[this, row, session](const QPoint &pos) { emit userMenuRequested(session, row->mapToGlobal(pos)); });
		connect(row, &VoiceProblemRow::muteMenuRequested, this,
				[this, session](const QPoint &pos) { emit muteMenuRequested(session, pos); });
		rows << row;
	}

	if (!m_mutedNames.isEmpty()) {
		TemporaryMutesRow *row = new TemporaryMutesRow(m_mutedNames);
		connect(row, &TemporaryMutesRow::unmuteMenuRequested, this, &VoiceProblemBar::unmuteMenuRequested);
		rows << row;
	}

	setRows(rows);
}
