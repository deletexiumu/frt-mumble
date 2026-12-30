// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_DATABASE_H_
#define MUMBLE_MUMBLE_DATABASE_H_

#include "Channel.h"
#include "Settings.h"
#include "UnresolvedServerAddress.h"
#include <QSqlDatabase>
#include <QtCore/QDateTime>

struct FavoriteServer {
	QString qsName;
	QString qsUsername;
	QString qsPassword;
	QString qsHostname;
	QString qsUrl;
	unsigned short usPort;
};

class Database : public QObject {
private:
	Q_OBJECT
	Q_DISABLE_COPY(Database)

	QSqlDatabase db;
	/// This function is called when no database location is configured
	/// in the config file. It tries to find an existing database file and
	/// creates a new one if none was found.
	bool findOrCreateDatabase();

public:
	Database(const QString &dbname);
	~Database() Q_DECL_OVERRIDE;

	QList< FavoriteServer > getFavorites();
	void setFavorites(const QList< FavoriteServer > &servers);
	void addFavorite(const FavoriteServer &server);
	bool isFavorite(const QString &hostname, unsigned short port);
	void setPassword(const QString &host, unsigned short port, const QString &user, const QString &pw);
	bool fuzzyMatch(QString &name, QString &user, QString &pw, QString &host, unsigned short port);

	bool isLocalIgnored(const QString &hash);
	void setLocalIgnored(const QString &hash, bool ignored);

	bool isLocalIgnoredTTS(const QString &hash);
	void setLocalIgnoredTTS(const QString &hash, bool ignoredTTS);

	bool isLocalMuted(const QString &hash);
	void setLocalMuted(const QString &hash, bool muted);
	void clearLocalMuted();
	/// @returns When the temporary mute of the user with the given hash ends, invalid if it already did
	QDateTime getTemporaryMuteEnd(const QString &hash);
	/// @param end When the temporary mute ends, invalid to remove it
	void setTemporaryMuteEnd(const QString &hash, const QDateTime &end);

	float getUserLocalVolume(const QString &hash);
	void setUserLocalVolume(const QString &hash, float volume);

	QString getUserLocalNickname(const QString &hash);
	void setUserLocalNickname(const QString &hash, const QString &nickname);

	ChannelFilterMode getChannelFilterMode(const QByteArray &server_cert_digest, unsigned int channel_id);
	void setChannelFilterMode(const QByteArray &server_cert_digest, unsigned int channel_id,
							  ChannelFilterMode filterMode);

	/// @returns The channels of the given server that the user has explicitly expanded (true) or collapsed (false),
	/// 	by the channel's ID
	QHash< unsigned int, bool > getChannelExpansions(const QByteArray &server_cert_digest);
	void setChannelExpansion(const QByteArray &server_cert_digest, unsigned int channel_id, bool expanded);
	void clearChannelExpansion(const QByteArray &server_cert_digest, unsigned int channel_id);
	void clearChannelExpansions(const QByteArray &server_cert_digest);

	/// @returns The IDs of the given server's channels that the user has marked as favorites
	QList< unsigned int > getFavoriteChannels(const QByteArray &server_cert_digest);
	void setChannelFavorite(const QByteArray &server_cert_digest, unsigned int channel_id, bool favorite);

	/// @returns The channels of the given server that the user was listening to when the connection last ended,
	/// 	with the volume adjustment (as a factor) that the user had set for each of them
	QHash< unsigned int, float > getListenedChannels(const QByteArray &server_cert_digest);
	/// Remembers (or forgets) that the user listens to the given channel, so that the listener can be set up again
	/// 	on the next connection. Remembering a channel again keeps its stored volume adjustment.
	void setChannelListened(const QByteArray &server_cert_digest, unsigned int channel_id, bool listened);
	/// Stores the volume adjustment (as a factor) of a remembered listener. Does nothing for other channels.
	void setListenedChannelVolume(const QByteArray &server_cert_digest, unsigned int channel_id, float factor);

	enum class ChannelUsage { Entered = 0, Listened = 1 };

	/// @returns The IDs of the channels of the given server that have been used in the given way, starting with the
	/// 	most frequently used one. The longer ago a usage is, the less it counts.
	QList< unsigned int > getFrequentChannels(const QByteArray &server_cert_digest, ChannelUsage usage);
	/// @param onlyIfUnknown Whether to do nothing if the channel has already been used in this way
	void recordChannelUsage(const QByteArray &server_cert_digest, unsigned int channel_id, ChannelUsage usage,
							bool onlyIfUnknown = false);
	void clearChannelUsage(const QByteArray &server_cert_digest, unsigned int channel_id);
	void clearChannelUsages(const QByteArray &server_cert_digest);

	QMap< UnresolvedServerAddress, unsigned int > getPingCache();
	void setPingCache(const QMap< UnresolvedServerAddress, unsigned int > &cache);

	bool seenComment(const QString &hash, const QByteArray &commenthash);
	void setSeenComment(const QString &hash, const QByteArray &commenthash);

	QByteArray blob(const QByteArray &hash);
	void setBlob(const QByteArray &hash, const QByteArray &blob);

	QStringList getTokens(const QByteArray &digest);
	void setTokens(const QByteArray &digest, QStringList &tokens);

	QList< Shortcut > getShortcuts(const QByteArray &digest);
	void setShortcuts(const QByteArray &digest, const QList< Shortcut > &shortcuts);

	void addFriend(const QString &name, const QString &hash);
	void removeFriend(const QString &hash);
	const QString getFriend(const QString &hash);
	const QMap< QString, QString > getFriends();

	const QString getDigest(const QString &hostname, unsigned short port);
	void setDigest(const QString &hostname, unsigned short port, const QString &digest);

	bool getUdp(const QByteArray &digest);
	void setUdp(const QByteArray &digest, bool udp);
};

#endif
