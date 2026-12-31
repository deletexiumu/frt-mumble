// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "ZipWriter.h"

#include <QtCore/QDate>
#include <QtCore/QTime>
#include <QtCore/QtEndian>

#include <array>
#include <limits>

namespace {

constexpr std::uint16_t ZIP_VERSION_NEEDED = 20;
// Bit 11: the names are UTF-8
constexpr std::uint16_t ZIP_FLAG_UTF8      = 0x0800;
constexpr std::uint16_t ZIP_METHOD_STORE   = 0;
constexpr std::uint16_t ZIP_METHOD_DEFLATE = 8;

void zipAppend16(QByteArray &out, std::uint16_t value) {
	char bytes[2];
	qToLittleEndian(value, bytes);
	out.append(bytes, 2);
}

void zipAppend32(QByteArray &out, std::uint32_t value) {
	char bytes[4];
	qToLittleEndian(value, bytes);
	out.append(bytes, 4);
}

std::array< std::uint32_t, 256 > zipMakeCrcTable() {
	std::array< std::uint32_t, 256 > table = {};
	for (std::uint32_t i = 0; i < 256; ++i) {
		std::uint32_t c = i;
		for (int k = 0; k < 8; ++k) {
			c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
		}
		table[i] = c;
	}
	return table;
}

/// The raw deflate stream inside qCompress's output, which is a 4-byte length followed by a zlib stream
/// (2-byte header, deflate data, 4-byte Adler-32).
QByteArray zipDeflate(const QByteArray &data) {
	const QByteArray compressed  = qCompress(data, 9);
	constexpr qsizetype overhead = 4 + 2 + 4;
	if (compressed.size() <= overhead) {
		return {};
	}
	return compressed.mid(4 + 2, compressed.size() - overhead);
}

} // namespace

ZipWriter::ZipWriter(const QString &path) : m_file(path) {
	m_failed = !m_file.open(QIODevice::WriteOnly | QIODevice::Truncate);
}

ZipWriter::~ZipWriter() {
	if (!m_closed) {
		close();
	}
}

bool ZipWriter::isOpen() const {
	return m_file.isOpen() && !m_failed;
}

QString ZipWriter::errorString() const {
	return m_file.errorString();
}

std::uint32_t ZipWriter::crc32(const QByteArray &data) {
	static const std::array< std::uint32_t, 256 > table = zipMakeCrcTable();

	std::uint32_t crc = 0xFFFFFFFFu;
	for (const char byte : data) {
		crc = table[(crc ^ static_cast< std::uint8_t >(byte)) & 0xFF] ^ (crc >> 8);
	}
	return crc ^ 0xFFFFFFFFu;
}

bool ZipWriter::addFile(const QString &name, const QByteArray &data, const QDateTime &modified) {
	if (!isOpen() || m_closed) {
		return false;
	}

	Entry entry;
	entry.name = name.toUtf8();

	QByteArray body = data.isEmpty() ? QByteArray() : zipDeflate(data);
	if (body.isEmpty() || body.size() >= data.size()) {
		body         = data;
		entry.method = ZIP_METHOD_STORE;
	} else {
		entry.method = ZIP_METHOD_DEFLATE;
	}

	constexpr qint64 limit = std::numeric_limits< std::uint32_t >::max();
	if (data.size() >= limit || m_file.pos() + body.size() + entry.name.size() + 100 >= limit) {
		m_failed = true;
		return false;
	}

	const QDateTime local = modified.toLocalTime();
	const QDate date      = local.date().year() < 1980 ? QDate(1980, 1, 1) : local.date();
	const QTime time      = local.time();
	entry.dosTime = static_cast< std::uint16_t >((time.hour() << 11) | (time.minute() << 5) | (time.second() / 2));
	entry.dosDate = static_cast< std::uint16_t >(((date.year() - 1980) << 9) | (date.month() << 5) | date.day());
	entry.crc     = crc32(data);
	entry.compressedSize = static_cast< std::uint32_t >(body.size());
	entry.size           = static_cast< std::uint32_t >(data.size());
	entry.offset         = static_cast< std::uint32_t >(m_file.pos());

	QByteArray header;
	zipAppend32(header, 0x04034b50);
	zipAppend16(header, ZIP_VERSION_NEEDED);
	zipAppend16(header, ZIP_FLAG_UTF8);
	zipAppend16(header, entry.method);
	zipAppend16(header, entry.dosTime);
	zipAppend16(header, entry.dosDate);
	zipAppend32(header, entry.crc);
	zipAppend32(header, entry.compressedSize);
	zipAppend32(header, entry.size);
	zipAppend16(header, static_cast< std::uint16_t >(entry.name.size()));
	zipAppend16(header, 0);
	header.append(entry.name);

	if (m_file.write(header) != header.size() || m_file.write(body) != body.size()) {
		m_failed = true;
		return false;
	}

	m_entries.append(entry);
	return true;
}

bool ZipWriter::close() {
	if (m_closed) {
		return !m_failed;
	}
	m_closed = true;
	if (!m_file.isOpen()) {
		return false;
	}

	const auto directoryOffset = static_cast< std::uint32_t >(m_file.pos());

	QByteArray directory;
	for (const Entry &entry : m_entries) {
		zipAppend32(directory, 0x02014b50);
		zipAppend16(directory, ZIP_VERSION_NEEDED);
		zipAppend16(directory, ZIP_VERSION_NEEDED);
		zipAppend16(directory, ZIP_FLAG_UTF8);
		zipAppend16(directory, entry.method);
		zipAppend16(directory, entry.dosTime);
		zipAppend16(directory, entry.dosDate);
		zipAppend32(directory, entry.crc);
		zipAppend32(directory, entry.compressedSize);
		zipAppend32(directory, entry.size);
		zipAppend16(directory, static_cast< std::uint16_t >(entry.name.size()));
		// Extra field, comment, disk number, internal and external attributes
		zipAppend16(directory, 0);
		zipAppend16(directory, 0);
		zipAppend16(directory, 0);
		zipAppend16(directory, 0);
		zipAppend32(directory, 0);
		zipAppend32(directory, entry.offset);
		directory.append(entry.name);
	}

	QByteArray end;
	zipAppend32(end, 0x06054b50);
	zipAppend16(end, 0);
	zipAppend16(end, 0);
	zipAppend16(end, static_cast< std::uint16_t >(m_entries.size()));
	zipAppend16(end, static_cast< std::uint16_t >(m_entries.size()));
	zipAppend32(end, static_cast< std::uint32_t >(directory.size()));
	zipAppend32(end, directoryOffset);
	zipAppend16(end, 0);

	if (m_file.write(directory) != directory.size() || m_file.write(end) != end.size()) {
		m_failed = true;
	}
	m_file.close();
	return !m_failed;
}
