// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "BadgeRowList.h"

#include <QtCore/QEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStyleOptionFocusRect>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

static constexpr int MARGIN           = 6;
static constexpr int EDGE_WIDTH       = 3;
static constexpr int ROW_PADDING      = 4;
static constexpr int ROW_GAP          = 1;
static constexpr int FILL_ALPHA       = 40;
static constexpr int HOVER_ALPHA      = 80;
static constexpr int DETAIL_OPACITY   = 150;
static constexpr int MIN_DETAIL_WIDTH = 40;

BadgeRow::BadgeRow(ChannelBadge::Types badges, const QString &name, const QString &detail,
				   Qt::TextElideMode detailElideMode, QWidget *parent)
	: QAbstractButton(parent), m_badges(badges), m_detail(detail), m_detailElideMode(detailElideMode) {
	setText(name);
	setCursor(Qt::PointingHandCursor);
	setFocusPolicy(Qt::TabFocus);
	setAttribute(Qt::WA_Hover);

	QStringList badgeTexts;
	for (ChannelBadge::Type type : ChannelBadge::displayOrder) {
		if (badges.testFlag(type)) {
			badgeTexts << ChannelBadge::text(type);
		}
	}
	setAccessibleName(QString::fromLatin1("%1: %2").arg(badgeTexts.join(QLatin1String(", ")), name));
}

QSize BadgeRow::sizeHint() const {
	return QSize(0, fontMetrics().height() + 2 * ROW_PADDING);
}

int BadgeRow::badgesWidth() const {
	int width = 0;
	for (ChannelBadge::Type type : ChannelBadge::displayOrder) {
		if (m_badges.testFlag(type)) {
			width += ChannelBadge::width(type, font()) + MARGIN;
		}
	}

	return width;
}

void BadgeRow::setReservedBadgesWidth(int width) {
	m_reservedBadgesWidth = width;
	update();
}

QToolButton *BadgeRow::addButton(const QString &text, bool square) {
	m_button       = new QToolButton(this);
	m_squareButton = square;
	m_button->setText(text);
	m_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_button->setAutoRaise(true);
	m_button->setCursor(Qt::ArrowCursor);
	m_button->setFocusPolicy(Qt::TabFocus);

	return m_button;
}

int BadgeRow::buttonWidth() const {
	if (!m_button) {
		return 0;
	}

	return m_squareButton ? height() : m_button->sizeHint().width();
}

void BadgeRow::resizeEvent(QResizeEvent *event) {
	QAbstractButton::resizeEvent(event);

	if (m_button) {
		const QRect button(width() - buttonWidth(), 0, buttonWidth(), height());
		m_button->setGeometry(QStyle::visualRect(layoutDirection(), rect(), button));
	}
}

void BadgeRow::paintEvent(QPaintEvent *) {
	QPainter painter(this);

	const auto toVisual = [this](const QRect &logical) {
		return QStyle::visualRect(layoutDirection(), rect(), logical);
	};

	QColor color;
	for (ChannelBadge::Type type : ChannelBadge::displayOrder) {
		if (m_badges.testFlag(type)) {
			color = ChannelBadge::color(type);
			break;
		}
	}
	QColor background = color;
	background.setAlpha(underMouse() ? HOVER_ALPHA : FILL_ALPHA);
	painter.fillRect(rect(), background);
	painter.fillRect(toVisual(QRect(0, 0, EDGE_WIDTH, height())), color);

	QRect remaining = rect().adjusted(EDGE_WIDTH + MARGIN, 0, -std::max(buttonWidth(), MARGIN), 0);

	const QColor textColor = palette().color(QPalette::WindowText);
	QRect badge            = remaining;
	for (ChannelBadge::Type type : ChannelBadge::displayOrder) {
		if (m_badges.testFlag(type)) {
			ChannelBadge::paint(painter, toVisual(badge), type, font(), textColor, layoutDirection());
			badge.adjust(ChannelBadge::width(type, font()) + MARGIN, 0, 0, 0);
		}
	}
	remaining.adjust(std::max(badgesWidth(), m_reservedBadgesWidth), 0, 0, 0);

	QFont nameFont = font();
	nameFont.setBold(true);
	const QFontMetrics nameMetrics(nameFont);
	const QString name = nameMetrics.elidedText(text(), Qt::ElideRight, remaining.width());

	painter.setFont(nameFont);
	painter.setPen(textColor);
	painter.drawText(toVisual(remaining), static_cast< int >(Qt::AlignLeading | Qt::AlignVCenter) | Qt::TextSingleLine,
					 name);
	remaining.adjust(nameMetrics.horizontalAdvance(name) + 2 * MARGIN, 0, 0, 0);

	// Don't bother with displaying details of which hardly anything is left
	if (remaining.width() > MIN_DETAIL_WIDTH) {
		QColor detailColor = textColor;
		detailColor.setAlpha(DETAIL_OPACITY);

		painter.setFont(font());
		painter.setPen(detailColor);
		painter.drawText(toVisual(remaining),
						 static_cast< int >(Qt::AlignLeading | Qt::AlignVCenter) | Qt::TextSingleLine,
						 fontMetrics().elidedText(m_detail, m_detailElideMode, remaining.width()));
	}

	if (hasFocus()) {
		QStyleOptionFocusRect option;
		option.initFrom(this);
		style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
	}
}

BadgeRowList::BadgeRowList(int maxVisibleRows, QWidget *parent)
	: QScrollArea(parent), m_maxVisibleRows(maxVisibleRows) {
	setFrameShape(QFrame::NoFrame);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	setWidgetResizable(true);
	setFocusPolicy(Qt::NoFocus);
	hide();
}

void BadgeRowList::changeEvent(QEvent *event) {
	QScrollArea::changeEvent(event);

	if (event->type() == QEvent::FontChange) {
		updateLayout();
	}
}

void BadgeRowList::setRows(const QList< BadgeRow * > &rows) {
	QWidget *content    = new QWidget();
	QVBoxLayout *layout = new QVBoxLayout(content);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(ROW_GAP);
	for (BadgeRow *row : rows) {
		layout->addWidget(row);
	}

	m_rows = rows;
	setWidget(content);
	updateLayout();
	setVisible(!rows.isEmpty());
}

void BadgeRowList::updateLayout() {
	int visibleHeight = 0;
	int badgesWidth   = 0;
	for (int i = 0; i < m_rows.size(); ++i) {
		badgesWidth = std::max(badgesWidth, m_rows[i]->badgesWidth());
		if (i < m_maxVisibleRows) {
			visibleHeight += m_rows[i]->sizeHint().height() + ROW_GAP;
		}
	}

	for (BadgeRow *row : m_rows) {
		row->setReservedBadgesWidth(badgesWidth);
	}
	setFixedHeight(visibleHeight);
}
