// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_WIDGETS_BADGEROWLIST_H_
#define MUMBLE_MUMBLE_WIDGETS_BADGEROWLIST_H_

#include "ChannelBadge.h"

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QScrollArea>

class QToolButton;

/// A clickable row that displays badges, a name and some details about it. The first badge determines its color.
class BadgeRow : public QAbstractButton {
	Q_OBJECT
	Q_DISABLE_COPY(BadgeRow)

public:
	/// @param detailElideMode Where to shorten the detail if there isn't enough space for it
	BadgeRow(ChannelBadge::Types badges, const QString &name, const QString &detail, Qt::TextElideMode detailElideMode,
			 QWidget *parent = nullptr);

	QSize sizeHint() const override;

	/// @returns The width of the badges, including the space behind each of them
	int badgesWidth() const;
	/// Reserves the given width for the badges, in order to align the names of multiple rows
	void setReservedBadgesWidth(int width);

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

	/// Adds a button at the end of the row
	///
	/// @param square Whether the button is only as wide as it is high
	QToolButton *addButton(const QString &text, bool square);

private:
	const ChannelBadge::Types m_badges;
	const QString m_detail;
	const Qt::TextElideMode m_detailElideMode;
	int m_reservedBadgesWidth = 0;
	/// The button at the end of the row, if any
	QToolButton *m_button = nullptr;
	bool m_squareButton   = false;

	/// @returns The width of the button at the end of the row
	int buttonWidth() const;
};

/// Displays rows below each other. It is only as high as its rows, and hidden if there are none.
class BadgeRowList : public QScrollArea {
	Q_OBJECT
	Q_DISABLE_COPY(BadgeRowList)

public:
	/// @param maxVisibleRows The number of rows after which the list starts to scroll instead of growing any further
	explicit BadgeRowList(int maxVisibleRows, QWidget *parent = nullptr);

protected:
	void changeEvent(QEvent *event) override;

	/// Replaces all rows
	void setRows(const QList< BadgeRow * > &rows);

private:
	const int m_maxVisibleRows;
	QList< BadgeRow * > m_rows;

	/// Adapts the height of the list and the alignment of the names to the current font
	void updateLayout();
};

#endif
