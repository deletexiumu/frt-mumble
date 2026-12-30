// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayUserGroup.h"

#include "Channel.h"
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

#include <QtCore/QTime>
#include <QtGui/QImageReader>
#include <QtWidgets/QGraphicsSceneContextMenuEvent>
#include <QtWidgets/QGraphicsSceneWheelEvent>
#include <QtWidgets/QInputDialog>

static constexpr qreal MINIMUM_ZOOM = 0.25;
static constexpr qreal MAXIMUM_ZOOM = 4;
static constexpr qreal ZOOM_STEP    = 0.875;

/// The height of the lines with the frame rate and the clock relative to the one of the game. By default, the names of
/// the users are equally large.
static constexpr qreal HEADER_LINE_HEIGHT = 1.0 / 32;
/// The size of the font that results in this height
static constexpr qreal DEFAULT_FONT_SIZE = 20;

static constexpr int COLUMN_SPACING = 4;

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
		items << qgi;
	}
	items.removeAll(&m_clock);
	items.removeAll(&m_frameRateText);

	QList< OverlayUser * > users;
	if (bShowExamples) {
		if (qlExampleUsers.isEmpty()) {
			qlExampleUsers << new OverlayUser(Settings::Passive, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Talking, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::MutedTalking, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Whispering, uiHeight, os);
			qlExampleUsers << new OverlayUser(Settings::Shouting, uiHeight, os);
		}

		users = qlExampleUsers;
		for (OverlayUser *ou : users) {
			items.removeAll(ou);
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
			users << ou;
		}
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
	for (OverlayUser *ou : users) {
		ou->updateUser(static_cast< unsigned int >(maxNameWidth));
		nameWidth = qMax(nameWidth, ou->nameWidth());
	}

	const OverlayUserLayout layout(*os, scale, nameWidth);
	const QRectF userBounds = layout.boundingRect();

	int width  = static_cast< int >(userBounds.width() + 0.5f) + 2 * pad;
	int height = static_cast< int >(userBounds.height() + 0.5f) + 2 * pad;

	int xOffset = -static_cast< int >(userBounds.left() + 0.5f) + pad;
	int yOffset = updateHeader() - static_cast< int >(userBounds.top() + 0.5f) + pad;

	int yPos = 0;
	int xPos = 0;

	for (OverlayUser *ou : users) {
		if (!ou->parentItem())
			ou->setParentItem(this);

		ou->setPos(xPos * (width + COLUMN_SPACING) + xOffset, yPos * (height + 4) + yOffset);
		ou->setLayout(layout);
		ou->show();

		if (static_cast< unsigned int >(xPos) >= (os->uiColumns - 1)) {
			xPos = 0;
			++yPos;
		} else {
			++xPos;
		}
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
