// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "UpdateManifest.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>

#include <openssl/evp.h>

#include <algorithm>
#include <memory>

namespace Updates {

const QByteArray SIGNING_PREFIX = QByteArrayLiteral("frt-mumble-update-manifest-v1\n");
const QString PLATFORM_MACOS    = QStringLiteral("macos");
const QString PLATFORM_WINDOWS  = QStringLiteral("windows");

namespace {
	constexpr int ENVELOPE_FORMAT = 1;
	constexpr int PAYLOAD_SCHEMA  = 1;

	void setError(QString *error, const QString &text) {
		if (error) {
			*error = text;
		}
	}

	bool decodeBase64(const QJsonValue &value, QByteArray &out) {
		if (!value.isString()) {
			return false;
		}
		const QByteArray::FromBase64Result result =
			QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
		if (!result) {
			return false;
		}
		out = *result;
		return true;
	}

	bool isLowerHex(const QByteArray &text, qsizetype length) {
		return text.size() == length && std::all_of(text.begin(), text.end(), [](char c) {
				   return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
			   });
	}

	std::optional< UpdateFile > parseFile(const QJsonObject &object) {
		UpdateFile file;
		file.name   = object.value(QLatin1String("name")).toString();
		file.sha256 = object.value(QLatin1String("sha256")).toString().toLatin1();
		// File names end up in paths; only what the release scripts produce is accepted.
		static const QRegularExpression namePattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
		if (!namePattern.match(file.name).hasMatch() || !isLowerHex(file.sha256, 64)) {
			return std::nullopt;
		}
		const QJsonValue size = object.value(QLatin1String("size"));
		if (!size.isDouble() || size.toDouble() < 0) {
			return std::nullopt;
		}
		file.size = static_cast< qint64 >(size.toDouble());
		for (const QJsonValue &url : object.value(QLatin1String("urls")).toArray()) {
			const QUrl parsed(url.toString(), QUrl::StrictMode);
			if (!parsed.isValid()) {
				return std::nullopt;
			}
			file.urls.append(parsed);
		}
		if (file.urls.isEmpty()) {
			return std::nullopt;
		}
		return file;
	}

	std::optional< PlatformRelease > parseRelease(const QJsonObject &object) {
		PlatformRelease release;
		release.version = object.value(QLatin1String("version")).toString();
		release.tag     = object.value(QLatin1String("tag")).toString();
		release.pageURL = QUrl(object.value(QLatin1String("pageURL")).toString(), QUrl::StrictMode);
		release.arch    = object.value(QLatin1String("arch")).toString();
		if (!parseVersion(release.version) || release.tag != QLatin1String("v") + release.version
			|| !release.pageURL.isValid() || release.arch.isEmpty()) {
			return std::nullopt;
		}
		for (const QJsonValue &value : object.value(QLatin1String("files")).toArray()) {
			std::optional< UpdateFile > file = parseFile(value.toObject());
			if (!file) {
				return std::nullopt;
			}
			release.files.append(*file);
		}
		if (release.files.isEmpty()) {
			return std::nullopt;
		}
		const QJsonValue packages = object.value(QLatin1String("packages"));
		if (!packages.isUndefined()) {
			const QJsonObject packageObject  = packages.toObject();
			std::optional< UpdateFile > full = parseFile(packageObject.value(QLatin1String("full")).toObject());
			if (!full) {
				return std::nullopt;
			}
			release.fullPackage = *full;
			for (const QJsonValue &value : packageObject.value(QLatin1String("deltas")).toArray()) {
				const QJsonObject delta                = value.toObject();
				const QString from                     = delta.value(QLatin1String("from")).toString();
				const std::optional< UpdateFile > file = parseFile(delta);
				if (!file || !parseVersion(from)) {
					return std::nullopt;
				}
				release.deltaPackages.append(DeltaPackage{ from, *file });
			}
		}
		return release;
	}

	/// The platform a heading names, or an empty string.
	QString platformOfHeading(const QString &title) {
		if (title.compare(QLatin1String("macOS"), Qt::CaseInsensitive) == 0) {
			return PLATFORM_MACOS;
		}
		if (title.compare(QLatin1String("Windows"), Qt::CaseInsensitive) == 0) {
			return PLATFORM_WINDOWS;
		}
		return QString();
	}
} // namespace

std::optional< ReleaseVersion > parseVersion(const QString &text) {
	static const QRegularExpression pattern(
		QStringLiteral("^(0|[1-9][0-9]{0,8})\\.(0|[1-9][0-9]{0,8})\\.(0|[1-9][0-9]{0,8})$"));
	const QRegularExpressionMatch match = pattern.match(text);
	if (!match.hasMatch()) {
		return std::nullopt;
	}
	return ReleaseVersion{ match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt() };
}

QString versionToString(const ReleaseVersion &version) {
	return QString::fromLatin1("%1.%2.%3").arg(version[0]).arg(version[1]).arg(version[2]);
}

bool verifyEd25519(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature) {
	if (publicKey.size() != 32 || signature.size() != 64) {
		return false;
	}
	std::unique_ptr< EVP_PKEY, decltype(&EVP_PKEY_free) > key(
		EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
									reinterpret_cast< const unsigned char * >(publicKey.constData()),
									static_cast< size_t >(publicKey.size())),
		&EVP_PKEY_free);
	if (!key) {
		return false;
	}
	std::unique_ptr< EVP_MD_CTX, decltype(&EVP_MD_CTX_free) > context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
	if (!context || EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1) {
		return false;
	}
	return EVP_DigestVerify(context.get(), reinterpret_cast< const unsigned char * >(signature.constData()),
							static_cast< size_t >(signature.size()),
							reinterpret_cast< const unsigned char * >(message.constData()),
							static_cast< size_t >(message.size()))
		   == 1;
}

QByteArray parsePublicKey(const QString &hex) {
	const QByteArray text = hex.trimmed().toLower().toLatin1();
	if (!isLowerHex(text, 64)) {
		return QByteArray();
	}
	return QByteArray::fromHex(text);
}

std::optional< Manifest > openManifest(const QByteArray &envelope, const QByteArray &publicKey, QString *error) {
	if (envelope.size() > MAX_MANIFEST_BYTES) {
		setError(error, QStringLiteral("manifest too large"));
		return std::nullopt;
	}
	const QJsonObject outer = QJsonDocument::fromJson(envelope).object();
	QByteArray payload;
	QByteArray signature;
	if (outer.value(QLatin1String("format")).toInt(-1) != ENVELOPE_FORMAT
		|| !decodeBase64(outer.value(QLatin1String("payload")), payload)
		|| !decodeBase64(outer.value(QLatin1String("signature")), signature)) {
		setError(error, QStringLiteral("malformed envelope"));
		return std::nullopt;
	}
	if (!verifyEd25519(publicKey, SIGNING_PREFIX + payload, signature)) {
		setError(error, QStringLiteral("bad signature"));
		return std::nullopt;
	}

	const QJsonObject body    = QJsonDocument::fromJson(payload).object();
	const QJsonValue sequence = body.value(QLatin1String("sequence"));
	if (body.value(QLatin1String("schema")).toInt(-1) != PAYLOAD_SCHEMA || !sequence.isDouble()) {
		setError(error, QStringLiteral("unsupported payload"));
		return std::nullopt;
	}
	Manifest manifest;
	manifest.sequence = static_cast< qint64 >(sequence.toDouble());

	const QJsonObject latest = body.value(QLatin1String("latest")).toObject();
	for (auto it = latest.constBegin(); it != latest.constEnd(); ++it) {
		std::optional< PlatformRelease > release = parseRelease(it.value().toObject());
		if (!release) {
			setError(error, QStringLiteral("malformed release for %1").arg(it.key()));
			return std::nullopt;
		}
		manifest.latest.insert(it.key(), *release);
	}
	for (const QJsonValue &value : body.value(QLatin1String("releases")).toArray()) {
		const QJsonObject object = value.toObject();
		ReleaseEntry entry;
		entry.version = object.value(QLatin1String("version")).toString();
		entry.notes   = object.value(QLatin1String("notes")).toString();
		for (const QJsonValue &platform : object.value(QLatin1String("platforms")).toArray()) {
			entry.platforms.append(platform.toString());
		}
		if (!parseVersion(entry.version)) {
			setError(error, QStringLiteral("malformed release entry"));
			return std::nullopt;
		}
		manifest.releases.append(entry);
	}
	return manifest;
}

bool isAcceptableAssetURL(const QUrl &url, const QUrl &testFeed) {
	if (!url.isValid() || !url.userInfo().isEmpty() || url.host().isEmpty()) {
		return false;
	}
	const QString text = url.toString(QUrl::FullyEncoded);
	if (text.contains(QLatin1Char('\\'))
		|| std::any_of(text.begin(), text.end(), [](QChar c) { return c.unicode() < 0x20 || c.unicode() == 0x7f; })) {
		return false;
	}
	if (testFeed.isValid()) {
		return url.scheme() == testFeed.scheme() && url.host() == testFeed.host() && url.port() == testFeed.port();
	}
	return url.scheme() == QLatin1String("https");
}

bool isAcceptablePageURL(const QUrl &url, const QString &repository) {
	return url.isValid() && url.scheme() == QLatin1String("https") && url.host() == QLatin1String("github.com")
		   && url.userInfo().isEmpty() && url.port() == -1
		   && url.path().startsWith(QLatin1Char('/') + repository + QLatin1String("/releases/"));
}

std::optional< PlatformRelease > offer(const Manifest &manifest, const QString &platform, const QString &arch,
									   const QString &runningVersion, const QString &skippedVersion, bool manual) {
	const auto it = manifest.latest.constFind(platform);
	if (it == manifest.latest.constEnd() || it->arch != arch) {
		return std::nullopt;
	}
	const std::optional< ReleaseVersion > offered = parseVersion(it->version);
	const std::optional< ReleaseVersion > running = parseVersion(runningVersion);
	if (!offered || !running || *offered <= *running) {
		return std::nullopt;
	}
	if (!manual && it->version == skippedVersion) {
		return std::nullopt;
	}
	return *it;
}

QList< ReleaseEntry > releasesSince(const Manifest &manifest, const QString &platform, const QString &runningVersion,
									const QString &offeredVersion) {
	const std::optional< ReleaseVersion > running = parseVersion(runningVersion);
	const std::optional< ReleaseVersion > offered = parseVersion(offeredVersion);
	QList< ReleaseEntry > result;
	if (!offered) {
		return result;
	}
	for (const ReleaseEntry &entry : manifest.releases) {
		const std::optional< ReleaseVersion > version = parseVersion(entry.version);
		if (!version || *version > *offered || (running && *version <= *running)
			|| !entry.platforms.contains(platform)) {
			continue;
		}
		result.append(entry);
	}
	std::sort(result.begin(), result.end(), [](const ReleaseEntry &a, const ReleaseEntry &b) {
		return *parseVersion(a.version) > *parseVersion(b.version);
	});
	if (result.size() > MAX_INTERMEDIATE_RELEASES) {
		result.resize(MAX_INTERMEDIATE_RELEASES);
	}
	return result;
}

QString notesForPlatform(const QString &notes, const QString &platform) {
	static const QRegularExpression marker(QStringLiteral("<!--\\s*platforms:[^>]*-->"));
	static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s+(.*?)\\s*#*\\s*$"));

	QStringList kept;
	// While inside a section that is dropped: the level of its heading.
	int skippingLevel = 0;
	bool inFence      = false;
	for (const QString &line : QString(notes).remove(marker).split(QLatin1Char('\n'))) {
		if (line.trimmed().startsWith(QLatin1String("```"))) {
			inFence = !inFence;
		}
		const QRegularExpressionMatch match = inFence ? QRegularExpressionMatch() : heading.match(line);
		if (match.hasMatch()) {
			const int level = static_cast< int >(match.captured(1).size());
			if (skippingLevel && level <= skippingLevel) {
				skippingLevel = 0;
			}
			if (!skippingLevel) {
				const QString named = platformOfHeading(match.captured(2));
				if (!named.isEmpty() && named != platform) {
					skippingLevel = level;
				}
				if (!named.isEmpty()) {
					continue;
				}
			}
		}
		if (!skippingLevel) {
			kept.append(line);
		}
	}
	return kept.join(QLatin1Char('\n')).trimmed();
}

bool isCheckDue(qint64 lastCheck, qint64 now, bool atLaunch) {
	if (lastCheck <= 0 || lastCheck > now) {
		return true;
	}
	return now - lastCheck >= (atLaunch ? MINIMUM_LAUNCH_GAP : CHECK_INTERVAL);
}

} // namespace Updates
