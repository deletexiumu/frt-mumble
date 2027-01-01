// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_CHANNELBADGE_H_
#define MUMBLE_MUMBLE_CHANNELBADGE_H_

#include <QtCore/QCoreApplication>
#include <QtCore/QFlags>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QFont>

class QPainter;
class QRect;

/// A small label that marks a channel as being the one the local user is in or as being listened to by them, or that
/// marks a user whose audio has a problem, who is muted for a while or who the local user listens only to
class ChannelBadge {
	Q_DECLARE_TR_FUNCTIONS(ChannelBadge)

public:
	enum Type {
		None = 0x0,
		/// The local user is in the channel
		Current = 0x1,
		/// The local user is listening to the channel
		Listening = 0x2,
		/// The local user is in one of the channel's descendants
		ContainsCurrent = 0x4,
		/// The local user is listening to one of the channel's descendants
		ContainsListening = 0x8,
		/// The user's audio contains an echo
		Echo = 0x10,
		/// The user's audio has loud bursts or clipping
		Harsh = 0x20,
		/// The local user muted the user for a while
		TemporarilyMuted = 0x40,
		/// The local user hears only this user and maybe a few others
		ListenOnly = 0x80
	};
	Q_DECLARE_FLAGS(Types, Type)

	/// All types in the order in which their badges are supposed to be displayed
	static constexpr Type displayOrder[] = { Current,    Listening, ContainsCurrent, ContainsListening,
											 ListenOnly, Echo,      Harsh,           TemporarilyMuted };

	static QString text(Type type);
	static QColor color(Type type);

	/// @param font The font of the text the badge is displayed next to
	/// @returns The width of the badge
	static int width(Type type, const QFont &font);
	/// Paints the badge at the leading edge of the given rectangle, centered vertically
	///
	/// @param textColor The color of the text the badge is displayed next to
	static void paint(QPainter &painter, const QRect &rect, Type type, const QFont &font, const QColor &textColor,
					  Qt::LayoutDirection direction);
};

Q_DECLARE_OPERATORS_FOR_FLAGS(ChannelBadge::Types)

#endif
