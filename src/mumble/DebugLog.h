// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_DEBUGLOG_H_
#define MUMBLE_MUMBLE_DEBUGLOG_H_

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <nlohmann/json.hpp>

#include <spdlog/common.h>

#include <atomic>

namespace google {
namespace protobuf {
	class Message;
} // namespace protobuf
} // namespace google

/// A detailed log for finding the cause of problems, written only while the user has turned it on.
///
/// It contains everything the regular log contains, plus the messages exchanged with the server, who starts and
/// stops talking, triggered shortcuts, changed settings and a summary of the connection, the audio and the process
/// every 30 seconds. Passwords, certificates, API keys, the crypto keys and the texts of chat messages and comments
/// are never written.
namespace DebugLog {

namespace detail {
	extern std::atomic_bool enabled;
} // namespace detail

/// Can be called from any thread. Call sites check this before building a message, so that the log costs nothing
/// while it is off.
inline bool enabled() {
	return detail::enabled.load(std::memory_order_relaxed);
}

/// Starts or stops writing the log files. Returns false if the files can't be opened.
bool setEnabled(bool enable);

/// Writes a line. Can be called from any thread.
void write(const char *category, const QString &message);

/// Writes a message exchanged with the server (except pings and voice).
void protoMessage(bool incoming, const google::protobuf::Message &message);

/// The folder the debug log files are written to.
QString directory();
/// The debug log files that exist, newest first.
QStringList files();

/// The file the regular log is written to (it is written whether the debug log is on or not).
QString regularLogPath();
/// The regular log files that exist, newest first.
QStringList regularLogFiles();

/// Forwards everything written to the regular log into the debug log while it is on. Added to the regular log once
/// at startup.
spdlog::sink_ptr forwardingSink();

/// Starts the periodic summary and watches the application and the settings. Call once from the main thread after
/// the main window exists.
void startMonitor();
/// Writes the summary of the connection, the audio and the process now (main thread only).
void writeSnapshot();

/// Version, system, Qt, screens and the paths in use, one item per line.
QString systemSummary();
/// The input and output devices of the audio systems in use (main thread only, after startup).
QString audioDevices();

/// The message in a single line, with secrets replaced by their size and long texts cut short.
QString describe(const google::protobuf::Message &message);
/// A copy of the settings without passwords, certificates and keys.
nlohmann::json redactSettings(const nlohmann::json &settings);

} // namespace DebugLog

#endif // MUMBLE_MUMBLE_DEBUGLOG_H_
