// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_ZIPWRITER_H_
#define MUMBLE_MUMBLE_ZIPWRITER_H_

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QList>
#include <QtCore/QString>

#include <cstdint>

/// Writes a zip archive that every system can open without extra software. Entries are compressed with deflate
/// (taken from qCompress), and the archive must stay below 4 GiB (no Zip64).
class ZipWriter {
public:
	explicit ZipWriter(const QString &path);
	~ZipWriter();

	bool isOpen() const;
	/// @param name The path inside the archive, with '/' between folders.
	bool addFile(const QString &name, const QByteArray &data, const QDateTime &modified = QDateTime::currentDateTime());
	/// Writes the table of contents. The archive can't be opened before this has been called.
	bool close();
	QString errorString() const;

	static std::uint32_t crc32(const QByteArray &data);

private:
	struct Entry {
		QByteArray name;
		std::uint16_t method;
		std::uint16_t dosTime;
		std::uint16_t dosDate;
		std::uint32_t crc;
		std::uint32_t compressedSize;
		std::uint32_t size;
		std::uint32_t offset;
	};

	QFile m_file;
	QList< Entry > m_entries;
	bool m_failed = false;
	bool m_closed = false;
};

#endif // MUMBLE_MUMBLE_ZIPWRITER_H_
