// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayUserGroup.h"

#include "Channel.h"
#include "ChannelBadge.h"
#include "ChannelListenerManager.h"
#include "ClientUser.h"
#include "Database.h"
#include "MainWindow.h"
#include "NetworkConfig.h"
#include "OverlayClient.h"
#include "OverlayEditor.h"
#include "OverlayText.h"
#include "OverlayUser.h"
#include "ServerHandler.h"
#include "User.h"
#include "Utils.h"
#include "Global.h"
#include "GlobalShortcut.h"

#include <QtCore/QSet>
#include <QtCore/QTime>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsSceneContextMenuEvent>
#include <QtWidgets/QGraphicsSceneWheelEvent>
#include <QtWidgets/QInputDialog>

#include <algorithm>

static constexpr qreal MINIMUM_ZOOM = 0.25;
static constexpr qreal MAXIMUM_ZOOM = 4;
static constexpr qreal ZOOM_STEP    = 0.875;

/// The height of the lines with the frame rate and the clock relative to the one of the game. By default, the names of
/// the users are equally large.
static constexpr qreal HEADER_LINE_HEIGHT = 1.0 / 32;
/// The size of the font that results in this height
static constexpr qreal DEFAULT_FONT_SIZE = 20;

static constexpr int COLUMN_SPACING = 4;
static constexpr int ROW_SPACING    = 4;

/// How much lighter the names of the channels are than the badges in the channel tree, in percent
static constexpr int HEADING_LIGHTNESS = 165;
/// The height of the names of the channels relative to the one of the names of the users
static constexpr qreal CHANNEL_HEADING_HEIGHT = 0.75;

template< typename T > QRectF OverlayGroup::boundingRect() const {
	QRectF qr;
	for (const QGraphicsItem *item : childItems())
		if (item->isVisible() && (item->type() == T::Type))
			qr |= item->boundingRect().translated(item->pos());

	return qr;
}

OverlayUserGroup::OverlayUserGroup(OverlaySettings *osptr)
	: OverlayGroup(), os(osptr), qgeiHandle(nullptr), m_clock(this), m_frameRateText(this), bShowExamples(false) {
}

OverlayUserGroup::~OverlayUserGroup() {
	reset();
}

void OverlayUserGroup::reset() {
	for (OverlayUser *ou : qlExampleUsers) {
		delete ou;
	}
	qlExampleUsers.clear();

	for (OverlayUser *ou : qmUsers) {
		delete ou;
	}
	qmUsers.clear();

	m_channelHeadings.clear();

	delete qgeiHandle;
	qgeiHandle = nullptr;
}

int OverlayUserGroup::type() const {
	return Type;
}

void OverlayUserGroup::contextMenuEvent(QGraphicsSceneContextMenuEvent *e) {
	e->accept();

	QMenu qm(Global::get().ocIntercept ? Global::get().mw : e->widget());

	QMenu *qmShow = qm.addMenu(OverlayClient::tr("Filter"));

	QAction *qaShowTalking = qmShow->addAction(OverlayClient::tr("Only talking"));
	qaShowTalking->setCheckable(true);
	if (os->osShow == OverlaySettings::Talking)
		qaShowTalking->setChecked(true);

	QAction *qaShowActive = qmShow->addAction(OverlayClient::tr("Talking and recently active"));
	qaShowActive->setCheckable(true);
	if (os->osShow == OverlaySettings::Active)
		qaShowActive->setChecked(true);

	QAction *qaShowHome = qmShow->addAction(OverlayClient::tr("All in current channel"));
	qaShowHome->setCheckable(true);
	if (os->osShow == OverlaySettings::HomeChannel)
		qaShowHome->setChecked(true);

	QAction *qaShowLinked = qmShow->addAction(OverlayClient::tr("All in linked channels"));
	qaShowLinked->setCheckable(true);
	if (os->osShow == OverlaySettings::LinkedChannels)
		qaShowLinked->setChecked(true);

	qmShow->addSeparator();

	QAction *qaShowSelf = qmShow->addAction(OverlayClient::tr("Always show yourself"));
	qaShowSelf->setCheckable(true);
	qaShowSelf->setEnabled(os->osShow == OverlaySettings::Talking || os->osShow == OverlaySettings::Active);
	if (os->bAlwaysSelf)
		qaShowSelf->setChecked(true);

	qmShow->addSeparator();

	QAction *qaConfigureRecentlyActiveTime =
		qmShow->addAction(OverlayClient::tr("Configure recently active time (%1 seconds)...").arg(os->uiActiveTime));
	qaConfigureRecentlyActiveTime->setEnabled(os->osShow == OverlaySettings::Active);

	QAction *qaGroupByChannel = qm.addAction(OverlayClient::tr("Group by channel"));
	qaGroupByChannel->setCheckable(true);
	qaGroupByChannel->setChecked(os->bGroupByChannel);

	QAction *qaHideAlliance = qm.addAction(OverlayClient::tr("Hide alliance in names"));
	qaHideAlliance->setCheckable(true);
	qaHideAlliance->setChecked(os->bHideAlliance);

	QMenu *qmColumns = qm.addMenu(OverlayClient::tr("Columns"));
	QAction *qaColumns[6];
	for (unsigned int i = 1; i <= 5; ++i) {
		qaColumns[i] = qmColumns->addAction(QString::number(i));
		qaColumns[i]->setCheckable(true);
		qaColumns[i]->setChecked(i == os->uiColumns);
	}

	QMenu *qmSort = qm.addMenu(OverlayClient::tr("Sort"));

	QAction *qaSortAlphabetically = qmSort->addAction(OverlayClient::tr("Alphabetically"));
	qaSortAlphabetically->setCheckable(true);
	if (os->osSort == OverlaySettings::Alphabetical)
		qaSortAlphabetically->setChecked(true);

	QAction *qaSortLastStateChange = qmSort->addAction(OverlayClient::tr("Last state change"));
	qaSortLastStateChange->setCheckable(true);
	if (os->osSort == OverlaySettings::LastStateChange)
		qaSortLastStateChange->setChecked(true);

	QAction *qaEdit = qm.addAction(OverlayClient::tr("Edit..."));
	QAction *qaZoom = qm.addAction(OverlayClient::tr("Reset Zoom"));

	QAction *act = qm.exec(e->screenPos());

	if (!act)
		return;

	if (act == qaEdit) {
		if (Global::get().ocIntercept) {
			QMetaObject::invokeMethod(Global::get().ocIntercept, "openEditor", Qt::QueuedConnection);
		} else {
			OverlayEditor oe(qApp->activeModalWidget(), nullptr, os);
			connect(&oe, SIGNAL(applySettings()), this, SLOT(updateLayout()));
			oe.exec();
		}
	} else if (act == qaZoom) {
		os->fZoom = 1.0f;
		updateLayout();
	} else if (act == qaShowTalking) {
		os->osShow = OverlaySettings::Talking;
		updateUsers();
	} else if (act == qaShowActive) {
		os->osShow = OverlaySettings::Active;
		updateUsers();
	} else if (act == qaShowHome) {
		os->osShow = OverlaySettings::HomeChannel;
		updateUsers();
	} else if (act == qaShowLinked) {
		os->osShow = OverlaySettings::LinkedChannels;
		updateUsers();
	} else if (act == qaShowSelf) {
		os->bAlwaysSelf = !os->bAlwaysSelf;
		updateUsers();
	} else if (act == qaConfigureRecentlyActiveTime) {
		// FIXME: This might not be the best place to configure this setting, but currently
		// there's not really a suitable place to put this. In the future an additional tab
		// might be added for some advanced overlay options, which could then include this
		// setting.
		bool ok;
		int newValue = QInputDialog::getInt(qm.parentWidget(), OverlayClient::tr("Configure recently active time"),
											OverlayClient::tr("Amount of seconds users remain active after talking:"),
											os->uiActiveTime, 1, 2147483647, 1, &ok);
		if (ok) {
			os->uiActiveTime = newValue;
		}
		updateUsers();
	} else if (act == qaGroupByChannel) {
		os->bGroupByChannel = !os->bGroupByChannel;
		updateUsers();
	} else if (act == qaHideAlliance) {
		os->bHideAlliance = !os->bHideAlliance;
		updateLayout();
	} else if (act == qaSortAlphabetically) {
		os->osSort = OverlaySettings::Alphabetical;
		updateUsers();
	} else if (act == qaSortLastStateChange) {
		os->osSort = OverlaySettings::LastStateChange;
		updateUsers();
	} else {
		for (unsigned int i = 1; i <= 5; ++i) {
			if (act == qaColumns[i]) {
				os->uiColumns = i;
				updateLayout();
			}
		}
	}
}

void OverlayUserGroup::wheelEvent(QGraphicsSceneWheelEvent *e) {
	e->accept();

	if (e->delta() != 0) {
		resize(e->delta() > 0);
	}
}

bool OverlayUserGroup::canResize(bool larger) const {
	return larger ? os->fZoom < MAXIMUM_ZOOM : os->fZoom > MINIMUM_ZOOM;
}

void OverlayUserGroup::resize(bool larger) {
	if (canResize(larger)) {
		os->fZoom *= larger ? 1 / ZOOM_STEP : ZOOM_STEP;
		updateLayout();
	}
}

bool OverlayUserGroup::sceneEventFilter(QGraphicsItem *watched, QEvent *e) {
	switch (e->type()) {
		case QEvent::GraphicsSceneMouseMove:
		case QEvent::GraphicsSceneMouseRelease:
			QMetaObject::invokeMethod(this, "moveUsers", Qt::QueuedConnection);
			break;
		default:
			break;
	}
	return OverlayGroup::sceneEventFilter(watched, e);
}

void OverlayUserGroup::moveUsers() {
	if (!qgeiHandle)
		return;

	setPosition(qgeiHandle->pos());

	const QRectF &sr = scene()->sceneRect();
	qgeiHandle->setPos(os->fX * sr.width(), os->fY * sr.height());
}

void OverlayUserGroup::setPosition(const QPointF &scenePos) {
	const QRectF &sr = scene()->sceneRect();

	os->fX = static_cast< float >(qBound(0.0, scenePos.x() / sr.width(), 1.0));
	os->fY = static_cast< float >(qBound(0.0, scenePos.y() / sr.height(), 1.0));

	updateUsers();
}

void OverlayUserGroup::moveTo(const QPointF &topLeft) {
	setPosition(topLeft - OverlayGroup::boundingRect().topLeft());
}

void OverlayUserGroup::setFrameRate(std::optional< int > frameRate) {
	m_frameRate = frameRate;
}

int OverlayUserGroup::updateHeader() {
	const bool showFrameRate = os->bFps && m_frameRate;
	m_frameRateText.setVisible(showFrameRate);
	m_clock.setVisible(os->bTime);

	const QSizeF sceneSize = scene()->sceneRect().size();

	int y              = 0;
	const auto addLine = [&](QGraphicsPixmapItem &item, const QString &text, const QFont &font, const QColor &color) {
		// Like the users, the lines grow with the game's window
		const qreal fontScale = font.pointSizeF() > 0 ? font.pointSizeF() / DEFAULT_FONT_SIZE : 1;
		const qreal height    = sceneSize.height() * os->fZoom * HEADER_LINE_HEIGHT * fontScale;

		item.setPixmap(OverlayTextLine(text, font)
						   .createPixmap(static_cast< unsigned int >(sceneSize.width() + 0.5),
										 static_cast< unsigned int >(height + 0.5), color));
		item.setPos(0, y);
		y += item.pixmap().height();
	};

	if (showFrameRate) {
		addLine(m_frameRateText, QString::fromLatin1("%1 FPS").arg(*m_frameRate), os->qfFps, os->qcFps);
	}
	if (os->bTime) {
		addLine(m_clock, QTime::currentTime().toString(), os->qfTime, os->qcTime);
	}

	return y;
}

QList< OverlayUserGroup::UserSection > OverlayUserGroup::groupByChannel(const QList< ClientUser * > &users) const {
	const ClientUser *self = ClientUser::get(Global::get().uiSession);
	if (!self || users.isEmpty()) {
		return {};
	}
	const Channel *home = self->cChannel;

	QList< const Channel * > channels;
	for (const ClientUser *user : users) {
		if (!channels.contains(user->cChannel)) {
			channels << user->cChannel;
		}
	}

	// All channels whose names have to be distinguishable
	QSet< const Channel * > audible(channels.cbegin(), channels.cend());
	audible << home;
	for (unsigned int id : Global::get().channelListenerManager->getListenedChannelsForUser(self->uiSession)) {
		if (const Channel *channel = Channel::get(id)) {
			audible << channel;
		}
	}

	if (!os->bGroupByChannel || audible.size() == 1) {
		UserSection section;
		for (ClientUser *user : users) {
			section.users << qmUsers.value(user);
		}
		return { section };
	}

	// The order must not depend on who is talking, so that the channels are always found in the same place
	std::sort(channels.begin(), channels.end(), [home](const Channel *first, const Channel *second) {
		if ((first == home) != (second == home)) {
			return first == home;
		}
		const int order = QString::localeAwareCompare(first->getPath(), second->getPath());
		return order != 0 ? order < 0 : first->iId < second->iId;
	});

	QList< UserSection > sections;
	for (const Channel *channel : channels) {
		UserSection section;

		section.heading       = channel->qsName;
		const bool isNameUsed = std::any_of(audible.cbegin(), audible.cend(), [channel](const Channel *other) {
			return other != channel && other->qsName == channel->qsName;
		});
		if (isNameUsed && channel->cParent) {
			section.heading = QString::fromLatin1("%1 / %2").arg(channel->cParent->qsName, channel->qsName);
		}

		if (channel == home) {
			section.color = ChannelBadge::color(ChannelBadge::Current).lighter(HEADING_LIGHTNESS);
		} else if (Global::get().channelListenerManager->isListening(self->uiSession, channel->iId)) {
			section.color = ChannelBadge::color(ChannelBadge::Listening).lighter(HEADING_LIGHTNESS);
		} else {
			section.color = os->qcChannel;
		}

		for (ClientUser *user : users) {
			if (user->cChannel == channel) {
				section.users << qmUsers.value(user);
			}
		}
		sections << section;
	}

	return sections;
}

int OverlayUserGroup::updateHeading(std::size_t index, const UserSection &section, const QPoint &pos, int width) {
	if (index == m_channelHeadings.size()) {
		m_channelHeadings.push_back(std::make_unique< ChannelHeading >(this));
	}
	ChannelHeading &heading = *m_channelHeadings[index];

	const qreal scale = scene()->sceneRect().height() * os->fZoom;
	const int height  = qMax(1, qRound(os->qrfUserName.height() * CHANNEL_HEADING_HEIGHT * scale));
	const int pad     = qRound(os->fBoxPad * scale);
	const QSize size(width, height + pad);

	if (heading.item.pixmap().size() != size || heading.name != section.heading || heading.color != section.color) {
		heading.name  = section.heading;
		heading.color = section.color;

		QPixmap pixmap(size);
		pixmap.fill(os->bBox ? os->qcBoxFill : QColor(Qt::transparent));
		// The end tells more about a channel than the middle, for example a number
		const QPixmap text = OverlayTextLine(section.heading, os->qfChannel)
								 .createPixmap(static_cast< unsigned int >(qMax(1, width - 2 * pad)),
											   static_cast< unsigned int >(height), section.color, Qt::ElideMiddle);
		QPainter painter(&pixmap);
		painter.drawPixmap(pad, pad, text);
		painter.end();

		heading.item.setPixmap(pixmap);
	}

	// As bright as the user who is most noticeable. The heading of a channel in which somebody is talking stands out.
	qreal opacity = 0;
	for (const OverlayUser *user : section.users) {
		opacity = qMax(opacity, user->talkStateOpacity());
	}
	heading.item.setOpacity(opacity);
	heading.item.setPos(pos);
	heading.item.show();

	return size.height();
}

void OverlayUserGroup::updateLayout() {
	prepareGeometryChange();
	reset();
	updateUsers();
}

void OverlayUserGroup::updateUsers() {
	const QRectF &sr = scene()->sceneRect();

	unsigned int uiHeight = static_cast< unsigned int >(sr.height() + 0.5f);

	QList< QGraphicsItem * > items;
	for (QGraphicsItem *qgi : childItems()) {
		if (qgi->type() == OverlayUser::Type) {
			items << qgi;
		}
	}

	QList< UserSection > sections;
	if (bShowExamples) {
		if (qlExampleUsers.isEmpty()) {
			qlExampleUsers << new OverlayUser(Settings::Passive, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Talking, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::MutedTalking, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Whispering, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Shouting, uiHeight, os);
		}

		for (OverlayUser *ou : qlExampleUsers) {
			items.removeAll(ou);
		}
		if (os->bGroupByChannel) {
			sections << UserSection{ Overlay::tr("Your channel"),
									 ChannelBadge::color(ChannelBadge::Current).lighter(HEADING_LIGHTNESS),
									 qlExampleUsers.mid(0, 3) };
			sections << UserSection{ Overlay::tr("Channel you listen to"),
									 ChannelBadge::color(ChannelBadge::Listening).lighter(HEADING_LIGHTNESS),
									 qlExampleUsers.mid(3) };
		} else {
			sections << UserSection{ {}, {}, qlExampleUsers };
		}

		if (!qgeiHandle) {
			qgeiHandle = new QGraphicsEllipseItem(QRectF(-4.0f, -4.0f, 8.0f, 8.0f));
			qgeiHandle->setPen(QPen(Qt::darkRed, 0.0f));
			qgeiHandle->setBrush(Qt::red);
			qgeiHandle->setZValue(0.5f);
			qgeiHandle->setFlag(QGraphicsItem::ItemIsMovable);
			qgeiHandle->setFlag(QGraphicsItem::ItemIsSelectable);
			qgeiHandle->setPos(sr.width() * os->fX, sr.height() * os->fY);
			scene()->addItem(qgeiHandle);
			qgeiHandle->show();
			qgeiHandle->installSceneEventFilter(this);
		}
	} else {
		delete qgeiHandle;
		qgeiHandle = nullptr;
	}

	ClientUser *self = ClientUser::get(Global::get().uiSession);
	if (self) {
		QList< ClientUser * > showusers;
		Channel *home = ClientUser::get(Global::get().uiSession)->cChannel;

		switch (os->osShow) {
			case OverlaySettings::LinkedChannels:
				for (Channel *c : home->allLinks()) {
					for (User *p : c->qlUsers) {
						showusers << static_cast< ClientUser * >(p);
					}
				}
				for (ClientUser *cu : ClientUser::getTalking()) {
					if (!showusers.contains(cu)) {
						showusers << cu;
					}
				}
				break;
			case OverlaySettings::HomeChannel:
				for (User *p : home->qlUsers) {
					showusers << static_cast< ClientUser * >(p);
				}
				for (ClientUser *cu : ClientUser::getTalking()) {
					if (!showusers.contains(cu)) {
						showusers << cu;
					}
				}
				break;
			case OverlaySettings::Active:
				showusers = ClientUser::getActive();
				if (os->bAlwaysSelf && !showusers.contains(self))
					showusers << self;
				break;
			default:
				showusers = ClientUser::getTalking();
				if (os->bAlwaysSelf && (self->tsState == Settings::Passive))
					showusers << self;
				break;
		}

		ClientUser::sortUsersOverlay(showusers);

		for (ClientUser *cu : showusers) {
			OverlayUser *ou = qmUsers.value(cu);
			if (!ou) {
				ou = new OverlayUser(cu, uiHeight, os);
				connect(cu, SIGNAL(destroyed(QObject *)), this, SLOT(userDestroyed(QObject *)));
				qmUsers.insert(cu, ou);
				ou->hide();
			} else {
				items.removeAll(ou);
			}
		}
		sections << groupByChannel(showusers);
	}

	for (QGraphicsItem *qgi : items) {
		scene()->removeItem(qgi);
		qgi->hide();
	}

	const qreal scale = uiHeight * os->fZoom;
	const int pad     = os->bBox ? static_cast< int >(scale * (os->fBoxPad + os->fBoxPenWidth) + 0.5f) : 0;

	// Names may only get as long as the columns fit into the game's window
	const OverlayUserLayout minimumLayout(*os, scale);
	const qreal columnWidth  = sr.width() / qMax(1u, os->uiColumns) - COLUMN_SPACING - 2 * pad;
	const qreal maxNameWidth = minimumLayout.nameSpace + qMax(0.0, columnWidth - minimumLayout.boundingRect().width());

	int nameWidth = 0;
	for (const UserSection &section : sections) {
		for (OverlayUser *ou : section.users) {
			ou->updateUser(static_cast< unsigned int >(maxNameWidth));
			nameWidth = qMax(nameWidth, ou->nameWidth());
		}
	}

	const OverlayUserLayout layout(*os, scale, nameWidth);
	const QRectF userBounds = layout.boundingRect();

	int width  = static_cast< int >(userBounds.width() + 0.5f) + 2 * pad;
	int height = static_cast< int >(userBounds.height() + 0.5f) + 2 * pad;

	int xOffset = -static_cast< int >(userBounds.left() + 0.5f) + pad;
	int yOffset = -static_cast< int >(userBounds.top() + 0.5f) + pad;

	int y                = updateHeader();
	std::size_t headings = 0;

	for (const UserSection &section : sections) {
		if (!section.heading.isEmpty()) {
			// The heading and the boxes below it form a common area
			const QRect box   = section.users.first()->boxRect(layout).translated(xOffset, yOffset).toRect();
			const int columns = static_cast< int >(qMin< qsizetype >(qMax(1u, os->uiColumns), section.users.size()));
			y += updateHeading(headings++, section, QPoint(box.left(), y),
							   (columns - 1) * (width + COLUMN_SPACING) + box.width())
				 - box.top();
		}

		unsigned int column = 0;
		for (OverlayUser *ou : section.users) {
			if (column > 0 && column >= os->uiColumns) {
				column = 0;
				y += height + ROW_SPACING;
			}

			if (!ou->parentItem())
				ou->setParentItem(this);

			ou->setPos(static_cast< int >(column) * (width + COLUMN_SPACING) + xOffset, y + yOffset);
			ou->setLayout(layout);
			ou->show();
			++column;
		}
		y += height + ROW_SPACING;
	}

	for (std::size_t i = headings; i < m_channelHeadings.size(); ++i) {
		m_channelHeadings[i]->item.hide();
	}

	QRectF br = boundingRect< OverlayUser >() | boundingRect< QGraphicsPixmapItem >();

	int basex = qBound< int >(0, static_cast< int >(sr.width() * os->fX + 0.5f),
							  static_cast< int >(sr.width() - br.width() + 0.5f));
	int basey = qBound< int >(0, static_cast< int >(sr.height() * os->fY + 0.5f),
							  static_cast< int >(sr.height() - br.height() + 0.5f));

	setPos(basex, basey);
}

void OverlayUserGroup::userDestroyed(QObject *obj) {
	OverlayUser *ou = qmUsers.take(obj);
	delete ou;
}
