// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "UpdatePackage.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QThread>

#include <algorithm>
#include <cstdio>
#include <optional>

#ifdef Q_OS_WIN
#	include "win.h"
#endif

namespace Updates {

const QString PORTABLE_FILE = QStringLiteral("portable.json");

namespace {
	const QByteArray PACKAGE_MAGIC     = QByteArrayLiteral("FRTPKG01");
	constexpr int PACKAGE_FORMAT       = 1;
	constexpr int PACKAGE_FORMAT_MODES = 2;
	constexpr qint64 MAX_HEADER_BYTES  = 1024 * 1024;
	constexpr qint64 MAX_BLOCK_BYTES   = 32 * 1024 * 1024;
	constexpr qint64 MAX_SKIP          = qint64(1) << 40;
	constexpr int MOVE_ATTEMPTS        = 20;
	constexpr unsigned long MOVE_PAUSE = 100;

	quint32 readLE32(const char *data) {
		quint32 value = 0;
		for (int i = 3; i >= 0; --i) {
			value = (value << 8) | static_cast< unsigned char >(data[i]);
		}
		return value;
	}

	qint64 readLE64(const char *data) {
		quint64 value = 0;
		for (int i = 7; i >= 0; --i) {
			value = (value << 8) | static_cast< unsigned char >(data[i]);
		}
		return static_cast< qint64 >(value);
	}

	bool isSha256Hex(const QByteArray &text) {
		return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) {
				   return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
			   });
	}

	UnpackResult failure(const QString &error, bool needsFullPackage = false) {
		UnpackResult result;
		result.error            = error;
		result.needsFullPackage = needsFullPackage;
		return result;
	}

	QString inDir(const QString &dir, const QString &path) { return dir + QLatin1Char('/') + path; }

	/// Renames within one volume. Windows allows renaming programs and libraries that are in use; a virus
	/// scanner may hold a file that was just written for a moment.
	bool moveFile(const QString &from, const QString &to) {
		if (!QDir().mkpath(QFileInfo(to).absolutePath())) {
			return false;
		}
#ifdef Q_OS_WIN
		const std::wstring source = QDir::toNativeSeparators(from).toStdWString();
		const std::wstring target = QDir::toNativeSeparators(to).toStdWString();
		for (int attempt = 0; attempt < MOVE_ATTEMPTS; ++attempt) {
			if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
				return true;
			}
			const DWORD error = GetLastError();
			if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_LOCK_VIOLATION) {
				return false;
			}
			QThread::msleep(MOVE_PAUSE);
		}
		return false;
#else
		return !QFileInfo::exists(to)
			   && std::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
#endif
	}

	std::optional< PackageHeader > parseHeader(const QByteArray &json, QString *error) {
		const QJsonObject object = QJsonDocument::fromJson(json).object();
		const int format         = object.value(QLatin1String("format")).toInt(-1);
		if (format != PACKAGE_FORMAT && format != PACKAGE_FORMAT_MODES) {
			*error = QStringLiteral("unknown package format");
			return std::nullopt;
		}
		PackageHeader header;
		header.version  = object.value(QLatin1String("version")).toString();
		header.base     = object.value(QLatin1String("base")).toString();
		header.hasModes = format == PACKAGE_FORMAT_MODES;
		QSet< QString > seen;
		for (const QJsonValue &value : object.value(QLatin1String("files")).toArray()) {
			const QJsonObject item = value.toObject();
			PackageFile file;
			file.path               = item.value(QLatin1String("path")).toString();
			file.sha256             = item.value(QLatin1String("sha256")).toString().toLatin1();
			file.baseSha256         = item.value(QLatin1String("baseSha256")).toString().toLatin1();
			const QString data      = item.value(QLatin1String("data")).toString();
			const QJsonValue size   = item.value(QLatin1String("size"));
			const QJsonValue blocks = item.value(QLatin1String("blocks"));
			const QJsonValue exec   = item.value(QLatin1String("executable"));
			if (!exec.isUndefined() && (!header.hasModes || !exec.isBool())) {
				*error = QStringLiteral("malformed file entry");
				return std::nullopt;
			}
			file.executable = exec.toBool(false);
			if (data == QLatin1String("full")) {
				file.data = PackageFile::Data::Full;
			} else if (data == QLatin1String("patch")) {
				file.data = PackageFile::Data::Patch;
			} else if (data == QLatin1String("same")) {
				file.data = PackageFile::Data::Same;
			} else {
				*error = QStringLiteral("unknown file data");
				return std::nullopt;
			}
			file.blocks = blocks.toInt(0);
			if (!isAcceptablePackagePath(file.path) || seen.contains(file.path.toLower()) || !isSha256Hex(file.sha256)
				|| !size.isDouble() || size.toDouble() < 0 || size.toDouble() > 4e9
				|| (file.data == PackageFile::Data::Patch) != isSha256Hex(file.baseSha256)
				|| (file.data == PackageFile::Data::Same) != (file.blocks == 0) || file.blocks < 0) {
				*error = QStringLiteral("malformed file entry");
				return std::nullopt;
			}
			file.size = static_cast< qint64 >(size.toDouble());
			seen.insert(file.path.toLower());
			header.files.append(file);
		}
		if (header.files.isEmpty()) {
			*error = QStringLiteral("the package lists no files");
			return std::nullopt;
		}
		const QJsonValue dirs = object.value(QLatin1String("dirs"));
		if (!dirs.isUndefined() && (!header.hasModes || !dirs.isArray())) {
			*error = QStringLiteral("malformed directory list");
			return std::nullopt;
		}
		for (const QJsonValue &value : dirs.toArray()) {
			const QString dir = value.toString();
			if (!isAcceptablePackagePath(dir) || seen.contains(dir.toLower())) {
				*error = QStringLiteral("malformed directory list");
				return std::nullopt;
			}
			seen.insert(dir.toLower());
			header.dirs.append(dir);
		}
		return header;
	}

	/// Reads the next block and uncompresses it.
	bool readBlock(QIODevice &device, QByteArray &out) {
		const QByteArray lengthBytes = device.read(4);
		if (lengthBytes.size() != 4) {
			return false;
		}
		const quint32 length = readLE32(lengthBytes.constData());
		if (length < 4 || length > MAX_BLOCK_BYTES) {
			return false;
		}
		const QByteArray packed = device.read(length);
		if (packed.size() != static_cast< qsizetype >(length)) {
			return false;
		}
		const quint32 expected = (quint32(static_cast< unsigned char >(packed[0])) << 24)
								 | (quint32(static_cast< unsigned char >(packed[1])) << 16)
								 | (quint32(static_cast< unsigned char >(packed[2])) << 8)
								 | quint32(static_cast< unsigned char >(packed[3]));
		if (expected > MAX_BLOCK_BYTES) {
			return false;
		}
		out = expected == 0 ? QByteArray() : qUncompress(packed);
		return out.size() == static_cast< qsizetype >(expected);
	}

	/// Writes data to the output and the hash; fails if the file would get larger than announced.
	class Output {
	public:
		Output(const QString &path, qint64 size) : m_file(path), m_size(size), m_hash(QCryptographicHash::Sha256) {}

		bool open() {
			return QDir().mkpath(QFileInfo(m_file.fileName()).absolutePath()) && m_file.open(QIODevice::WriteOnly);
		}

		bool write(const char *data, qint64 length) {
			if (length > m_size - m_written || m_file.write(data, length) != length) {
				return false;
			}
			m_hash.addData(QByteArrayView(data, length));
			m_written += length;
			return true;
		}

		bool finish(const QByteArray &sha256) {
			const bool flushed = m_file.flush();
			m_file.close();
			return flushed && m_written == m_size && m_hash.result().toHex() == sha256;
		}

		qint64 written() const { return m_written; }

	private:
		QFile m_file;
		qint64 m_size;
		qint64 m_written = 0;
		QCryptographicHash m_hash;
	};

	bool writeFull(QIODevice &package, const PackageFile &entry, Output &output) {
		QByteArray block;
		for (int i = 0; i < entry.blocks; ++i) {
			if (!readBlock(package, block) || !output.write(block.constData(), block.size())) {
				return false;
			}
		}
		return true;
	}

	bool writePatch(QIODevice &package, const PackageFile &entry, const QString &basePath, Output &output) {
		QFile base(basePath);
		if (!base.open(QIODevice::ReadOnly)) {
			return false;
		}
		const qint64 baseSize = base.size();
		const uchar *old      = baseSize > 0 ? base.map(0, baseSize) : nullptr;
		if (baseSize > 0 && !old) {
			return false;
		}
		qint64 oldPos = 0;
		QByteArray block;
		QByteArray sum;
		for (int i = 0; i < entry.blocks; ++i) {
			if (!readBlock(package, block)) {
				return false;
			}
			const char *data = block.constData();
			const qint64 end = block.size();
			qint64 pos       = 0;
			while (pos < end) {
				if (end - pos < 24) {
					return false;
				}
				const qint64 x = readLE64(data + pos);
				const qint64 y = readLE64(data + pos + 8);
				const qint64 z = readLE64(data + pos + 16);
				pos += 24;
				if (x < 0 || y < 0 || x > end - pos || y > end - pos - x || oldPos < 0 || x > baseSize - oldPos
					|| z < -MAX_SKIP || z > MAX_SKIP) {
					return false;
				}
				sum.resize(static_cast< qsizetype >(x));
				for (qint64 j = 0; j < x; ++j) {
					sum[static_cast< qsizetype >(j)] =
						static_cast< char >(static_cast< unsigned char >(data[pos + j]) + old[oldPos + j]);
				}
				if (!output.write(sum.constData(), x) || !output.write(data + pos + x, y)) {
					return false;
				}
				pos += x + y;
				oldPos += x + z;
			}
		}
		return true;
	}

	QStringList readPortableList(const QString &path) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_HEADER_BYTES) {
			return {};
		}
		QStringList result;
		for (const QJsonValue &value :
			 QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("files")).toArray()) {
			if (isAcceptablePackagePath(value.toString())) {
				result.append(value.toString());
			}
		}
		return result;
	}
} // namespace

bool isAcceptablePackagePath(const QString &path) {
	// "_" for the _CodeSignature of an app bundle.
	static const QRegularExpression part(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9._-]*$"));
	if (path.isEmpty() || path == PORTABLE_FILE) {
		return false;
	}
	const QStringList parts = path.split(QLatin1Char('/'));
	return std::all_of(parts.begin(), parts.end(), [](const QString &text) {
		return part.match(text).hasMatch() && !text.endsWith(QLatin1Char('.'));
	});
}

QByteArray sha256OfFile(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return QByteArray();
	}
	QCryptographicHash hash(QCryptographicHash::Sha256);
	if (!hash.addData(&file)) {
		return QByteArray();
	}
	return hash.result().toHex();
}

UnpackResult unpackPackage(const QString &packagePath, const QString &version, const QString &baseDir,
						   const QString &targetDir, const QString &stagingDir) {
	QFile package(packagePath);
	if (!package.open(QIODevice::ReadOnly)) {
		return failure(QStringLiteral("cannot open the package"));
	}
	const QByteArray start = package.read(12);
	if (start.size() != 12 || start.left(8) != PACKAGE_MAGIC) {
		return failure(QStringLiteral("not an update package"));
	}
	const quint32 headerLength = readLE32(start.constData() + 8);
	if (headerLength > MAX_HEADER_BYTES) {
		return failure(QStringLiteral("package header too large"));
	}
	QString error;
	const std::optional< PackageHeader > header = parseHeader(package.read(headerLength), &error);
	if (!header) {
		return failure(error);
	}
	if (header->version != version) {
		return failure(QStringLiteral("the package is for version %1").arg(header->version));
	}
	if (!QDir().mkpath(stagingDir)) {
		return failure(QStringLiteral("cannot create the staging directory"));
	}

	UnpackResult result;
	result.header = *header;
	for (const QString &dir : header->dirs) {
		if (!QDir().mkpath(inDir(stagingDir, dir))) {
			return failure(QStringLiteral("%1: cannot create the directory").arg(dir));
		}
	}
	const auto setMode = [&header](const QString &path, const PackageFile &entry) {
		if (!header->hasModes) {
			return true;
		}
		QFileDevice::Permissions mode =
			QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther;
		if (entry.executable) {
			mode |= QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther;
		}
		return QFile::setPermissions(path, mode);
	};
	QByteArray skipped;
	for (const PackageFile &entry : header->files) {
		const QString staged   = inDir(stagingDir, entry.path);
		const QString basePath = inDir(baseDir, entry.path);
		const bool present     = !targetDir.isEmpty() && sha256OfFile(inDir(targetDir, entry.path)) == entry.sha256;
		if (present) {
			for (int i = 0; i < entry.blocks; ++i) {
				if (!readBlock(package, skipped)) {
					return failure(QStringLiteral("%1: damaged block").arg(entry.path));
				}
			}
			continue;
		}
		if (entry.data == PackageFile::Data::Same) {
			if (sha256OfFile(basePath) != entry.sha256) {
				return failure(QStringLiteral("%1: not the file of version %2").arg(entry.path, header->base), true);
			}
			if (!QDir().mkpath(QFileInfo(staged).absolutePath()) || !QFile::copy(basePath, staged)
				|| sha256OfFile(staged) != entry.sha256 || !setMode(staged, entry)) {
				return failure(QStringLiteral("%1: cannot copy").arg(entry.path));
			}
			result.staged.append(entry.path);
			continue;
		}
		if (entry.data == PackageFile::Data::Patch && sha256OfFile(basePath) != entry.baseSha256) {
			return failure(QStringLiteral("%1: not the file of version %2").arg(entry.path, header->base), true);
		}
		Output output(staged, entry.size);
		if (!output.open()) {
			return failure(QStringLiteral("%1: cannot write").arg(entry.path));
		}
		const bool written = entry.data == PackageFile::Data::Full ? writeFull(package, entry, output)
																   : writePatch(package, entry, basePath, output);
		if (!output.finish(entry.sha256) || !written) {
			return failure(QStringLiteral("%1: the unpacked file is wrong").arg(entry.path));
		}
		if (!setMode(staged, entry)) {
			return failure(QStringLiteral("%1: cannot set its mode").arg(entry.path));
		}
		result.staged.append(entry.path);
	}
	if (!package.atEnd()) {
		return failure(QStringLiteral("data after the last file"));
	}
	result.succeeded = true;
	return result;
}

SwapResult swapIn(const UnpackResult &unpacked, const QString &stagingDir, const QString &targetDir,
				  const QString &backupDir) {
	struct Move {
		QString from;
		QString to;
	};
	QList< Move > done;
	const auto move = [&done](const QString &from, const QString &to) {
		if (!moveFile(from, to)) {
			return false;
		}
		done.append({ from, to });
		return true;
	};
	const auto fail = [&done](const QString &error) {
		for (auto it = done.crbegin(); it != done.crend(); ++it) {
			if (!moveFile(it->to, it->from)) {
				qWarning("Updater: cannot move %s back to %s", qPrintable(it->to), qPrintable(it->from));
			}
		}
		return SwapResult{ false, error };
	};

	for (const QString &path : unpacked.staged) {
		const QString target = inDir(targetDir, path);
		if (QFileInfo::exists(target) && !move(target, inDir(backupDir, path))) {
			return fail(QStringLiteral("%1: cannot move the old file aside").arg(path));
		}
		if (!move(inDir(stagingDir, path), target)) {
			return fail(QStringLiteral("%1: cannot move the new file in place").arg(path));
		}
	}

	QSet< QString > kept;
	QJsonArray list;
	for (const PackageFile &file : unpacked.header.files) {
		kept.insert(file.path.toLower());
		list.append(file.path);
	}
	for (const QString &path : readPortableList(inDir(targetDir, PORTABLE_FILE))) {
		const QString target = inDir(targetDir, path);
		if (!kept.contains(path.toLower()) && QFileInfo(target).isFile() && !move(target, inDir(backupDir, path))) {
			return fail(QStringLiteral("%1: cannot remove the old file").arg(path));
		}
	}

	QJsonObject portable;
	portable.insert(QLatin1String("format"), PACKAGE_FORMAT);
	portable.insert(QLatin1String("files"), list);
	QSaveFile file(inDir(targetDir, PORTABLE_FILE));
	if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(portable).toJson()) < 0 || !file.commit()) {
		return fail(QStringLiteral("cannot write %1").arg(PORTABLE_FILE));
	}
	return SwapResult{ true, QString() };
}

} // namespace Updates
