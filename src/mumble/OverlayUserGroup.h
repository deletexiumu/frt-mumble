// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_OVERLAYUSERGROUP_H_
#define MUMBLE_MUMBLE_OVERLAYUSERGROUP_H_

#include "Overlay.h"

#include <memory>
#include <optional>
#include <vector>

class Channel;
class OverlayUser;

/// Everything the overlay displays: the frame rate and the clock, if enabled, with the list of users below them. All of
/// this is a single component that gets moved as a whole.

class OverlayUserGroup : public QObject, public OverlayGroup {
private:
	Q_OBJECT
	Q_DISABLE_COPY(OverlayUserGroup)

public:
	enum { Type = UserType + 3 };

protected:
	OverlaySettings *os;

	QMap< QObject *, OverlayUser * > qmUsers;
	QList< OverlayUser * > qlExampleUsers;

	QGraphicsEllipseItem *qgeiHandle;

	void contextMenuEvent(QGraphicsSceneContextMenuEvent *e) Q_DECL_OVERRIDE;
	void wheelEvent(QGraphicsSceneWheelEvent *e) Q_DECL_OVERRIDE;
	bool sceneEventFilter(QGraphicsItem *, QEvent *e) Q_DECL_OVERRIDE;
	void setPosition(const QPointF &scenePos);

private:
	QGraphicsPixmapItem m_clock;
	QGraphicsPixmapItem m_frameRateText;
	std::optional< int > m_frameRate;

	/// Updates the lines with the frame rate and the clock
	/// @returns The height of the lines or 0 if there is nothing to display in them
	int updateHeader();

	/// The name of a channel above the users in it
	struct ChannelHeading {
		QGraphicsPixmapItem item;
		QString name;
		QColor color;

		ChannelHeading(QGraphicsItem *parent) : item(parent) {}
	};
	std::vector< std::unique_ptr< ChannelHeading > > m_channelHeadings;

	/// The users below a common heading
	struct UserSection {
		/// Empty if there is no heading
		QString heading;
		QColor color;
		QList< OverlayUser * > users;
	};

	/// Distributes the users to the channels that they are in. There is only one section without a heading if nobody
	/// from outside of the own channel can be heard.
	QList< UserSection > groupByChannel(const QList< ClientUser * > &users) const;
	/// Displays the name of a channel
	/// @param index The number of the heading, counted from the top
	/// @returns The height of the heading in pixels
	int updateHeading(std::size_t index, const UserSection &section, const QPoint &pos, int width);
protected slots:
	void userDestroyed(QObject *);
	void moveUsers();

public:
	bool bShowExamples;

	OverlayUserGroup(OverlaySettings *);
	~OverlayUserGroup() Q_DECL_OVERRIDE;

	int type() const Q_DECL_OVERRIDE;
	/// Moves the visible area to the given point of the scene
	void moveTo(const QPointF &topLeft);
	/// Sets the frame rate that gets displayed after the next update if this is enabled in the settings
	void setFrameRate(std::optional< int > frameRate);
	/// @returns Whether the overlay hasn't reached its maximum or minimum size yet
	bool canResize(bool larger) const;
	/// Makes everything one step larger or smaller, if possible
	void resize(bool larger);
public slots:
	void reset();
	void updateUsers();
	void updateLayout();
};

#endif
