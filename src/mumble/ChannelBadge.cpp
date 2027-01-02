// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ChannelBadge.h"

#include <QtCore/QRect>
#include <QtGui/QFontInfo>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtWidgets/QStyle>

#include <algorithm>

constexpr ChannelBadge::Type ChannelBadge::displayOrder[];

static constexpr int HORIZONTAL_PADDING = 5;
static constexpr int VERTICAL_PADDING   = 1;

static QFont badgeFont(const QFont &font) {
	QFont smallFont = font;
	smallFont.setPixelSize(std::max(9, qRound(QFontInfo(font).pixelSize() * 0.8)));
	smallFont.setBold(false);
	smallFont.setItalic(false);

	return smallFont;
}

QString ChannelBadge::text(Type type) {
	switch (type) {
		case Current:
			return tr("Current");
		case Listening:
			return tr("Listening");
		case ContainsCurrent:
			return tr("Current inside");
		case ContainsListening:
			return tr("Listening inside");
		case Echo:
			return tr("Echo");
		case Harsh:
			return tr("Harsh");
		case TemporarilyMuted:
			return tr("Muted for a while");
		case ListenOnly:
			return tr("Listen only");
		case None:
			break;
	}

	return QString();
}

QColor ChannelBadge::color(Type type) {
	switch (type) {
		case Current:
		case ContainsCurrent:
			return QColor(0x1f, 0x6f, 0xc4);
		case Listening:
		case ContainsListening:
			return QColor(0xb4, 0x5f, 0x06);
		case Echo:
			return QColor(0x7b, 0x3f, 0xb5);
		case Harsh:
			return QColor(0xc0, 0x39, 0x2b);
		case TemporarilyMuted:
			return QColor(0x7f, 0x8c, 0x8d);
		case ListenOnly:
			return QColor(0x1e, 0x84, 0x49);
		case None:
			break;
	}

	return QColor();
}

int ChannelBadge::width(Type type, const QFont &font) {
	return QFontMetrics(badgeFont(font)).horizontalAdvance(text(type)) + 2 * HORIZONTAL_PADDING;
}

void ChannelBadge::paint(QPainter &painter, const QRect &rect, Type type, const QFont &font, const QColor &textColor,
						 Qt::LayoutDirection direction) {
	const QFont smallFont = badgeFont(font);
	const int height      = std::min(QFontMetrics(smallFont).height() + 2 * VERTICAL_PADDING, rect.height());
	const QRect badge     = QStyle::alignedRect(direction, Qt::AlignLeading | Qt::AlignVCenter,
                                            QSize(ChannelBadge::width(type, font), height), rect);
	const bool filled     = type == Current || type == Listening || type == Echo || type == Harsh || type == ListenOnly;

	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setFont(smallFont);

	if (filled) {
		painter.setPen(Qt::NoPen);
		painter.setBrush(color(type));
	} else {
		painter.setPen(color(type));
		painter.setBrush(Qt::NoBrush);
	}
	painter.drawRoundedRect(QRectF(badge).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);

	painter.setPen(filled ? QColor(Qt::white) : textColor);
	painter.drawText(badge, Qt::AlignCenter, text(type));

	painter.restore();
}
