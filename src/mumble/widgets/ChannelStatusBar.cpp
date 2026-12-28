// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ChannelStatusBar.h"

#include <QtCore/QEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStyleOptionFocusRect>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

static constexpr int MARGIN       = 6;
static constexpr int EDGE_WIDTH   = 3;
static constexpr int ROW_PADDING  = 4;
static constexpr int FILL_ALPHA   = 40;
static constexpr int HOVER_ALPHA  = 80;
static constexpr int PATH_OPACITY = 150;

ChannelStatusRow::ChannelStatusRow(ChannelBadge::Type type, const QString &name, const QStringList &path,
								   QWidget *parent)
	: QAbstractButton(parent), m_type(type), m_path(path.join(QString::fromUtf8(" \u203a "))) {
	setText(name);
	setCursor(Qt::PointingHandCursor);
	setFocusPolicy(Qt::TabFocus);
	setAttribute(Qt::WA_Hover);
	setToolTip(m_path.isEmpty() ? name : m_path + QString::fromUtf8(" \u203a ") + name);
	setAccessibleName(QString::fromLatin1("%1: %2").arg(ChannelBadge::text(type), name));
	setAccessibleDescription(tr("Shows the channel in the channel tree"));

	if (type == ChannelBadge::Listening) {
		m_button = new QToolButton(this);
		m_button->setText(QString::fromUtf8("\u2715"));
		m_button->setAutoRaise(true);
		m_button->setCursor(Qt::ArrowCursor);
		m_button->setFocusPolicy(Qt::TabFocus);
		m_button->setToolTip(tr("Stop listening to this channel"));
		m_button->setAccessibleName(tr("Stop listening to %1").arg(name));
		connect(m_button, &QToolButton::clicked, this, &ChannelStatusRow::stopListeningRequested);
	}
}

QSize ChannelStatusRow::sizeHint() const {
	return QSize(0, fontMetrics().height() + 2 * ROW_PADDING);
}

int ChannelStatusRow::buttonWidth() const {
	if (!m_button) {
		return 0;
	}

	return m_button->menu() ? m_button->sizeHint().width() : height();
}

void ChannelStatusRow::setFrequentChannelsMenu(QMenu *menu) {
	m_button = new QToolButton(this);
	m_button->setText(tr("Frequent"));
	m_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_button->setAutoRaise(true);
	m_button->setCursor(Qt::ArrowCursor);
	m_button->setFocusPolicy(Qt::TabFocus);
	m_button->setMenu(menu);
	m_button->setPopupMode(QToolButton::InstantPopup);
	m_button->setToolTip(tr("Enter or listen to a channel you frequently use"));
	m_button->setAccessibleName(tr("Frequently used channels"));
}

void ChannelStatusRow::resizeEvent(QResizeEvent *event) {
	QAbstractButton::resizeEvent(event);

	if (m_button) {
		const QRect button(width() - buttonWidth(), 0, buttonWidth(), height());
		m_button->setGeometry(QStyle::visualRect(layoutDirection(), rect(), button));
	}
}

void ChannelStatusRow::paintEvent(QPaintEvent *) {
	QPainter painter(this);

	const auto toVisual = [this](const QRect &logical) {
		return QStyle::visualRect(layoutDirection(), rect(), logical);
	};

	QColor background = ChannelBadge::color(m_type);
	background.setAlpha(underMouse() ? HOVER_ALPHA : FILL_ALPHA);
	painter.fillRect(rect(), background);
	painter.fillRect(toVisual(QRect(0, 0, EDGE_WIDTH, height())), ChannelBadge::color(m_type));

	QRect remaining = rect().adjusted(EDGE_WIDTH + MARGIN, 0, -std::max(buttonWidth(), MARGIN), 0);

	const QColor textColor = palette().color(QPalette::WindowText);
	ChannelBadge::paint(painter, toVisual(remaining), m_type, font(), textColor, layoutDirection());

	// Align the names of all rows, regardless of the width of their badge
	const int badgeWidth = std::max(ChannelBadge::width(ChannelBadge::Current, font()),
									ChannelBadge::width(ChannelBadge::Listening, font()));
	remaining.adjust(badgeWidth + MARGIN, 0, 0, 0);

	QFont nameFont = font();
	nameFont.setBold(true);
	const QFontMetrics nameMetrics(nameFont);
	const QString name = nameMetrics.elidedText(text(), Qt::ElideRight, remaining.width());

	painter.setFont(nameFont);
	painter.setPen(textColor);
	painter.drawText(toVisual(remaining), static_cast< int >(Qt::AlignLeading | Qt::AlignVCenter) | Qt::TextSingleLine,
					 name);
	remaining.adjust(nameMetrics.horizontalAdvance(name) + 2 * MARGIN, 0, 0, 0);

	// Don't bother with displaying a path of which hardly anything is left
	if (remaining.width() > badgeWidth) {
		QColor pathColor = textColor;
		pathColor.setAlpha(PATH_OPACITY);

		painter.setFont(font());
		painter.setPen(pathColor);
		painter.drawText(toVisual(remaining),
						 static_cast< int >(Qt::AlignLeading | Qt::AlignVCenter) | Qt::TextSingleLine,
						 fontMetrics().elidedText(m_path, Qt::ElideLeft, remaining.width()));
	}

	if (hasFocus()) {
		QStyleOptionFocusRect option;
		option.initFrom(this);
		style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
	}
}

bool ChannelStatusBar::Entry::operator==(const Entry &other) const {
	return type == other.type && channelID == other.channelID && name == other.name && path == other.path;
}

ChannelStatusBar::ChannelStatusBar(QWidget *parent) : QScrollArea(parent) {
	setFrameShape(QFrame::NoFrame);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	setWidgetResizable(true);
	setFocusPolicy(Qt::NoFocus);
	setAccessibleName(tr("Your channels"));
	hide();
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

void ChannelStatusBar::changeEvent(QEvent *event) {
	QScrollArea::changeEvent(event);

	if (event->type() == QEvent::FontChange) {
		rebuild();
	}
}

void ChannelStatusBar::rebuild() {
	QWidget *content    = new QWidget();
	QVBoxLayout *layout = new QVBoxLayout(content);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(1);

	int visibleHeight = 0;
	for (int i = 0; i < m_entries.size(); ++i) {
		const Entry &entry           = m_entries[i];
		const unsigned int channelID = entry.channelID;

		ChannelStatusRow *row = new ChannelStatusRow(entry.type, entry.name, entry.path, content);
		connect(row, &ChannelStatusRow::clicked, this, [this, channelID]() { emit channelClicked(channelID); });
		connect(row, &ChannelStatusRow::stopListeningRequested, this,
				[this, channelID]() { emit stopListeningRequested(channelID); });
		if (entry.type == ChannelBadge::Current && m_frequentChannelsMenu) {
			row->setFrequentChannelsMenu(m_frequentChannelsMenu);
		}
		layout->addWidget(row);

		if (i < MAX_VISIBLE_ROWS) {
			visibleHeight += row->sizeHint().height() + layout->spacing();
		}
	}

	setWidget(content);
	setFixedHeight(visibleHeight);
	setVisible(!m_entries.isEmpty());
}
