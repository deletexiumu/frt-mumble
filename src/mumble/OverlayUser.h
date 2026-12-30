// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYUSER_H_
#define MUMBLE_MUMBLE_OVERLAYUSER_H_

#include <QtCore/QtGlobal>

#include "Overlay.h"

/// The areas of the parts of a user, in pixels
struct OverlayUserLayout {
	QRectF name;
	QRectF channel;
	QRectF mutedDeafened;
	QRectF avatar;
	/// The width of the longest name that fits without the icon for muted and deafened users covering it
	qreal nameSpace;

	/// Uses the areas from the settings and widens the one of the name if it is too narrow. The parts next to the name
	/// move accordingly.
	/// @param scale The size in pixels of one unit of the areas in the settings
	/// @param nameWidth The width in pixels of the name that has to fit
	OverlayUserLayout(const OverlaySettings &settings, qreal scale, qreal nameWidth = 0);

	QRectF boundingRect() const;
};

class OverlayUser : public OverlayGroup {
private:
	Q_DISABLE_COPY(OverlayUser)
public:
	enum { Type = UserType + 1 };

protected:
	QGraphicsPixmapItem *qgpiMuted, *qgpiDeafened;
	QGraphicsPixmapItem *qgpiAvatar;
	/// One for each talk state
	static constexpr int NAME_COUNT = 5;
	QGraphicsPixmapItem *qgpiName[NAME_COUNT];
	QGraphicsPixmapItem *qgpiChannel;
	QGraphicsPathItem *qgpiBox;

	OverlaySettings *os;

	unsigned int uiSize;
	ClientUser *cuUser;
	Settings::TalkState tsColor;

	QString qsName;
	QString qsChannelName;
	QByteArray qbaAvatar;

	void setup();
	/// @returns The width of the box's border in pixels or 0 if there is none
	qreal boxPenWidth() const;

public:
	OverlayUser(ClientUser *cu, unsigned int uiSize, OverlaySettings *osptr);
	OverlayUser(Settings::TalkState ts, unsigned int uiSize, OverlaySettings *osptr);
	/// @param maxNameWidth The width in pixels above which the beginning of the name is left out
	void updateUser(unsigned int maxNameWidth);
	void updateLayout();
	/// @returns The width of the displayed name in pixels or 0 if there is none
	int nameWidth() const;
	/// @returns The area of the box around the given layout including its border
	QRectF boxRect(const OverlayUserLayout &layout) const;
	/// Moves all parts to the given areas
	void setLayout(const OverlayUserLayout &layout);

	int type() const Q_DECL_OVERRIDE;
	/// @returns The given name without the alliance if it looks like "ALLIANCE-CORP-Name", otherwise the whole name
	static QString withoutAlliance(const QString &name);
	/// @returns How visible the user is, depending on whether they are talking
	qreal talkStateOpacity() const;
	static QRectF scaledRect(const QRectF &qr, qreal scale);
	static QPointF alignedPosition(const QRectF &box, const QRectF &item, Qt::Alignment a);
};

#endif
