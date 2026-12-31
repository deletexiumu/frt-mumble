// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayUser.h"

#include "Channel.h"
#include "ClientUser.h"
#include "Database.h"
#include "MainWindow.h"
#include "NetworkConfig.h"
#include "OverlayText.h"
#include "ServerHandler.h"
#include "User.h"
#include "Utils.h"
#include "Global.h"
#include "GlobalShortcut.h"

#include <QtCore/QBuffer>
#include <QtCore/QRegularExpression>
#include <QtGui/QImageReader>

OverlayUserLayout::OverlayUserLayout(const OverlaySettings &settings, qreal scale, qreal nameWidth)
	: name(OverlayUser::scaledRect(settings.qrfUserName, scale)),
	  channel(settings.bChannel ? OverlayUser::scaledRect(settings.qrfChannel, scale) : QRectF()),
	  mutedDeafened(OverlayUser::scaledRect(settings.qrfMutedDeafened, scale)),
	  avatar(OverlayUser::scaledRect(settings.qrfAvatar, scale)), nameSpace(name.width()) {
	const bool centered   = settings.qaUserName & Qt::AlignHCenter;
	const bool growsLeft  = centered || (settings.qaUserName & Qt::AlignRight);
	const bool growsRight = centered || !growsLeft;

	if (settings.bMutedDeafened && mutedDeafened.intersects(name)) {
		const bool iconIsRight = mutedDeafened.center().x() > name.center().x();
		if (iconIsRight ? growsRight : growsLeft) {
			nameSpace = qMax(0.0, nameSpace - (centered ? 2 : 1) * mutedDeafened.intersected(name).width());
		}
	}

	const qreal growth = qMax(0.0, nameWidth - nameSpace);
	const qreal left   = growsLeft ? (centered ? growth / 2 : growth) : 0;
	const qreal right  = growth - left;

	for (QRectF *part : { &channel, &mutedDeafened, &avatar }) {
		if (part->bottom() <= name.top() || part->top() >= name.bottom()) {
			continue;
		}
		if (part->center().x() < name.center().x()) {
			part->translate(-left, 0);
		} else if (part->center().x() > name.center().x()) {
			part->translate(right, 0);
		}
	}

	name.adjust(-left, 0, right, 0);
	nameSpace += growth;
}

QRectF OverlayUserLayout::boundingRect() const {
	return avatar | channel | mutedDeafened | name;
}

OverlayUser::OverlayUser(ClientUser *cu, unsigned int height, OverlaySettings *osptr)
	: OverlayGroup(), os(osptr), uiSize(height), cuUser(cu), tsColor(Settings::Passive) {
	setup();
	updateLayout();
}

OverlayUser::OverlayUser(Settings::TalkState ts, unsigned int height, OverlaySettings *osptr)
	: OverlayGroup(), os(osptr), uiSize(height), cuUser(nullptr), tsColor(ts) {
	qsChannelName = Overlay::tr("Channel");

	setup();
	updateLayout();
}

int OverlayUser::type() const {
	return Type;
}

void OverlayUser::setup() {
	qgpiMuted = new QGraphicsPixmapItem(this);
	qgpiMuted->hide();

	qgpiDeafened = new QGraphicsPixmapItem(this);
	qgpiDeafened->hide();

	qgpiAvatar = new QGraphicsPixmapItem(this);

	for (int i = 0; i < NAME_COUNT; ++i) {
		qgpiName[i] = new QGraphicsPixmapItem(this);
		qgpiName[i]->hide();
	}

	qgpiChannel = new QGraphicsPixmapItem(this);
	qgpiChannel->hide();

	qgpiBox = new QGraphicsPathItem(this);
	qgpiBox->hide();
}

template< typename T > int roundToInt(T value) {
	return static_cast< int >(value + 0.5f);
}

template< typename T > unsigned int roundToUInt(T value) {
	return static_cast< unsigned int >(value + 0.5f);
}

void OverlayUser::updateLayout() {
	QPixmap pm;

	const double scaleFactor = uiSize * os->fZoom;

	if (scene())
		uiSize = static_cast< unsigned int >(scene()->sceneRect().height() + 0.5);

	prepareGeometryChange();

	for (QGraphicsPixmapItem *name : qgpiName)
		name->setPixmap(pm);

	qgpiAvatar->setPixmap(pm);
	qgpiChannel->setPixmap(pm);

	{
		QImageReader qir(QLatin1String("skin:muted_self.svg"));
		QSize sz = qir.size();
		sz.scale(roundToInt(os->qrfMutedDeafened.width() * scaleFactor),
				 roundToInt(os->qrfMutedDeafened.height() * scaleFactor), Qt::KeepAspectRatio);
		qir.setScaledSize(sz);
		qgpiMuted->setPixmap(QPixmap::fromImage(qir.read()));
	}

	{
		QImageReader qir(QLatin1String("skin:deafened_self.svg"));
		QSize sz = qir.size();
		sz.scale(roundToInt(os->qrfMutedDeafened.width() * scaleFactor),
				 roundToInt(os->qrfMutedDeafened.height() * scaleFactor), Qt::KeepAspectRatio);
		qir.setScaledSize(sz);
		qgpiDeafened->setPixmap(QPixmap::fromImage(qir.read()));
	}

	qgpiMuted->setZValue(1.0f);
	qgpiMuted->setOpacity(os->fMutedDeafened);

	qgpiDeafened->setZValue(1.0f);
	qgpiDeafened->setOpacity(os->fMutedDeafened);

	qgpiAvatar->setOpacity(os->fAvatar);

	for (int i = 0; i < NAME_COUNT; ++i) {
		qgpiName[i]->setZValue(2.0f);
		qgpiName[i]->setOpacity(os->fUserName);
	}
	qgpiChannel->setZValue(3.0f);
	qgpiChannel->setOpacity(os->fChannel);

	const qreal pw = boxPenWidth();
	qgpiBox->setPos(0.0f, 0.0f);
	qgpiBox->setZValue(-1.0f);
	qgpiBox->setPen(pw > 0 ? QPen(os->qcBoxPen, pw) : Qt::NoPen);
	qgpiBox->setBrush(qFuzzyCompare(static_cast< float >(os->qcBoxFill.alphaF()), 0.0f) ? Qt::NoBrush : os->qcBoxFill);
	qgpiBox->setOpacity(1.0f);

	if (!cuUser) {
		switch (tsColor) {
			case Settings::Passive:
				qsName = Overlay::tr("Silent");
				break;
			case Settings::Talking:
				qsName = Overlay::tr("Talking");
				break;
			case Settings::MutedTalking:
				qsName = QObject::tr("Talking (muted)");
				break;
			case Settings::Whispering:
				qsName = Overlay::tr("Whisper");
				break;
			case Settings::Shouting:
				qsName = Overlay::tr("Shout");
				break;
		}
	}
}

qreal OverlayUser::boxPenWidth() const {
	const bool haspen =
		(os->qcBoxPen != os->qcBoxFill) && (!qFuzzyCompare(static_cast< float >(os->qcBoxPen.alphaF()), 0.0f));
	return haspen ? qMax< qreal >(1.0f, os->fBoxPenWidth * uiSize * os->fZoom) : 0.0f;
}

int OverlayUser::nameWidth() const {
	return qgpiName[0]->pixmap().width();
}

QRectF OverlayUser::boxRect(const OverlayUserLayout &layout) const {
	const qreal margin = boxPenWidth() + os->fBoxPad * uiSize * os->fZoom;
	return layout.boundingRect().adjusted(-margin, -margin, margin, margin);
}

void OverlayUser::setLayout(const OverlayUserLayout &layout) {
	const auto align = [](QGraphicsPixmapItem *item, const QRectF &area, Qt::Alignment alignment) {
		item->setPos(alignedPosition(area, item->boundingRect(), alignment));
	};

	for (QGraphicsPixmapItem *name : qgpiName)
		align(name, layout.name, os->qaUserName);
	align(qgpiChannel, layout.channel, os->qaChannel);
	align(qgpiMuted, layout.mutedDeafened, os->qaMutedDeafened);
	align(qgpiDeafened, layout.mutedDeafened, os->qaMutedDeafened);
	align(qgpiAvatar, layout.avatar, os->qaAvatar);

	const qreal pw     = boxPenWidth();
	const qreal border = pw / 2.0f;
	QPainterPath pp;
	pp.addRoundedRect(boxRect(layout).adjusted(border, border, -border, -border), 2.0f * pw, 2.0f * pw);
	qgpiBox->setPath(pp);
}

void OverlayUser::updateUser(unsigned int maxNameWidth) {
	const double scaleFactor = uiSize * os->fZoom;

	if (os->bUserName && (qgpiName[0]->pixmap().isNull() || (cuUser && (qsName != cuUser->qsName)))) {
		if (cuUser)
			qsName = cuUser->qsName;

		OverlayTextLine tl(os->bHideAlliance ? withoutAlliance(qsName) : qsName, os->qfUserName);
		for (int i = 0; i < NAME_COUNT; ++i) {
			qgpiName[i]->setPixmap(tl.createPixmap(maxNameWidth, roundToUInt(os->qrfUserName.height() * scaleFactor),
												   os->qcUserName[static_cast< std::size_t >(i)], Qt::ElideLeft));
		}
	}

	if (os->bChannel && (qgpiChannel->pixmap().isNull() || (cuUser && (qsChannelName != cuUser->cChannel->qsName)))) {
		if (cuUser)
			qsChannelName = cuUser->cChannel->qsName;

		const QPixmap &pm = OverlayTextLine(qsChannelName, os->qfChannel)
								.createPixmap(roundToUInt(os->qrfChannel.width() * scaleFactor),
											  roundToUInt(os->qrfChannel.height() * scaleFactor), os->qcChannel);
		qgpiChannel->setPixmap(pm);
	}

	if (os->bAvatar && (qgpiAvatar->pixmap().isNull() || (cuUser && (qbaAvatar != cuUser->qbaTextureHash)))) {
		if (cuUser)
			qbaAvatar = cuUser->qbaTextureHash;

		QImage img;

		if (!qbaAvatar.isNull() && cuUser->qbaTexture.isEmpty()) {
			Global::get().o->requestTexture(cuUser);
		} else if (qbaAvatar.isNull()) {
			QImageReader qir(QLatin1String("skin:default_avatar.svg"));
			QSize sz = qir.size();
			sz.scale(roundToInt(os->qrfAvatar.width() * scaleFactor), roundToInt(os->qrfAvatar.height() * scaleFactor),
					 Qt::KeepAspectRatio);
			qir.setScaledSize(sz);
			img = qir.read();
		} else {
			QBuffer qb(&cuUser->qbaTexture);
			qb.open(QIODevice::ReadOnly);

			QImageReader qir(&qb, cuUser->qbaTextureFormat);
			QSize sz = qir.size();
			sz.scale(roundToInt(os->qrfAvatar.width() * scaleFactor), roundToInt(os->qrfAvatar.height() * scaleFactor),
					 Qt::KeepAspectRatio);
			qir.setScaledSize(sz);
			img = qir.read();
		}

		qgpiAvatar->setPixmap(QPixmap::fromImage(img));
	}

	if (cuUser) {
		ClientUser *self = ClientUser::get(Global::get().uiSession);

		if (os->bMutedDeafened) {
			if (cuUser->bDeaf || cuUser->bSelfDeaf) {
				qgpiMuted->hide();
				qgpiDeafened->show();
			} else if (cuUser->bMute || cuUser->bSelfMute || cuUser->bLocalMute || cuUser->bSuppress) {
				qgpiMuted->show();
				qgpiDeafened->hide();
			} else {
				qgpiMuted->hide();
				qgpiDeafened->hide();
			}
		} else {
			qgpiMuted->hide();
			qgpiDeafened->hide();
		}

		bool samechannel = self && (self->cChannel == cuUser->cChannel);
		qgpiChannel->setVisible(os->bChannel && !samechannel);

		tsColor = cuUser->tsState;
	} else {
		qgpiChannel->setVisible(os->bChannel && (tsColor != Settings::Passive) && (tsColor != Settings::Talking));
		qgpiMuted->setVisible(os->bMutedDeafened && tsColor == Settings::MutedTalking);
		qgpiDeafened->hide();
	}

	// The icon takes the place of the avatar if it would cover it
	const bool iconCoversAvatar = (qgpiMuted->isVisibleTo(this) || qgpiDeafened->isVisibleTo(this))
								  && os->qrfMutedDeafened.contains(os->qrfAvatar);
	qgpiAvatar->setVisible(os->bAvatar && !iconCoversAvatar);

	if (os->bUserName)
		for (int i = 0; i < NAME_COUNT; ++i)
			qgpiName[i]->setVisible(i == tsColor);
	else
		for (int i = 0; i < NAME_COUNT; ++i)
			qgpiName[i]->setVisible(false);

	qgpiBox->setVisible(os->bBox);

	setOpacity(talkStateOpacity());
}

QString OverlayUser::withoutAlliance(const QString &name) {
	// The tickers of alliances and corporations have up to five characters
	static const QRegularExpression alliance(
		QStringLiteral("^\\s*[\\p{Lu}\\p{N}.]{1,5}\\s*-\\s*(?=[^-/\\s]{1,5}\\s*-\\s*[^-\\s])"),
		QRegularExpression::UseUnicodePropertiesOption);
	const QRegularExpressionMatch match = alliance.match(name);
	return match.hasMatch() ? name.mid(match.capturedLength()) : name;
}

qreal OverlayUser::talkStateOpacity() const {
	return os->fUser[tsColor];
}

QRectF OverlayUser::scaledRect(const QRectF &qr, qreal scale) {
	return QRectF(qr.x() * scale, qr.y() * scale, qr.width() * scale, qr.height() * scale);
}

QPointF OverlayUser::alignedPosition(const QRectF &box, const QRectF &item, Qt::Alignment a) {
	qreal boxw = box.width();
	qreal boxh = box.height();

	qreal itemw = item.width();
	qreal itemh = item.height();

	qreal wdiff = boxw - itemw;
	qreal hdiff = boxh - itemh;

	qreal xofs = box.x() - item.x();
	qreal yofs = box.y() - item.y();

	if (a & Qt::AlignRight)
		xofs += wdiff;
	else if (a & Qt::AlignHCenter)
		xofs += wdiff * 0.5f;

	if (a & Qt::AlignBottom)
		yofs += hdiff;
	else if (a & Qt::AlignVCenter)
		yofs += hdiff * 0.5f;

	return QPointF(static_cast< int >(xofs + 0.5f), static_cast< int >(yofs + 0.5f));
}
