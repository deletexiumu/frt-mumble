// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "DebugLog.h"

#include "AudioInput.h"
#include "AudioOutput.h"
#include "Branding.h"
#include "Channel.h"
#include "ChannelListenerManager.h"
#include "ClientUser.h"
#include "JSONSerialization.h"
#include "ListenOnly.h"
#include "NetworkConfig.h"
#include "QtUtils.h"
#include "ServerHandler.h"
#include "Version.h"
#include "Global.h"

#include "crypto/CryptState.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFileInfo>
#include <QtCore/QLocale>
#include <QtCore/QSysInfo>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>

#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <google/protobuf/text_format.h>

#include <spdlog/logger.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <boost/accumulators/statistics/count.hpp>
#include <boost/accumulators/statistics/mean.hpp>
#include <boost/accumulators/statistics/variance.hpp>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#ifdef Q_OS_MACOS
#	include <mach/mach.h>
#	include <sys/resource.h>
#endif
#ifdef Q_OS_WIN
#	include "win.h"

#	include <psapi.h>
#endif

namespace DebugLog {

namespace detail {
	std::atomic_bool enabled = false;
} // namespace detail

namespace {

	constexpr std::size_t DEBUG_LOG_FILE_SIZE  = 10 * 1024 * 1024;
	constexpr std::size_t DEBUG_LOG_FILE_COUNT = 5;
	constexpr int SNAPSHOT_INTERVAL_MS         = 30 * 1000;
	constexpr int MAX_TEXT_LENGTH              = 200;

	/// Fields of the server messages that hold secrets, private texts or other people's addresses.
	const std::set< std::string > &secretProtoFields() {
		static const std::set< std::string > fields = { "password",       "tokens",          "key",
														"client_nonce",   "server_nonce",    "texture",
														"comment",        "description",     "message",
														"plugin_context", "plugin_identity", "data",
														"certificates",   "address" };
		return fields;
	}

	struct State {
		std::mutex mutex;
		std::shared_ptr< spdlog::sinks::dist_sink_mt > dist = std::make_shared< spdlog::sinks::dist_sink_mt >();
		std::shared_ptr< spdlog::logger > logger;
		spdlog::sink_ptr fileSink;

		State() {
			logger = std::make_shared< spdlog::logger >("debug", dist);
			logger->set_level(spdlog::level::trace);
			// Lines must be on disk if the program crashes right afterwards
			logger->flush_on(spdlog::level::trace);
		}
	};

	State &state() {
		// Never destroyed: other static objects may still log while the program exits
		static State *s = new State();
		return *s;
	}

	/// Cuts UTF-8 text to a length without splitting a character.
	std::string shorten(const std::string &text) {
		if (text.size() <= static_cast< std::size_t >(MAX_TEXT_LENGTH)) {
			return text;
		}
		std::size_t end = MAX_TEXT_LENGTH;
		while (end > 0 && (static_cast< unsigned char >(text[end]) & 0xC0) == 0x80) {
			--end;
		}
		return text.substr(0, end) + "...";
	}

	void redactProto(google::protobuf::Message &message) {
		using google::protobuf::FieldDescriptor;

		const google::protobuf::Reflection *reflection = message.GetReflection();
		std::vector< const FieldDescriptor * > fields;
		reflection->ListFields(message, &fields);

		for (const FieldDescriptor *field : fields) {
			if (field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE) {
				if (field->is_repeated()) {
					for (int i = 0; i < reflection->FieldSize(message, field); ++i) {
						redactProto(*reflection->MutableRepeatedMessage(&message, field, i));
					}
				} else {
					redactProto(*reflection->MutableMessage(&message, field));
				}
				continue;
			}
			if (field->cpp_type() != FieldDescriptor::CPPTYPE_STRING) {
				continue;
			}

			const bool secret = secretProtoFields().count(std::string(field->name())) > 0;
			const bool bytes  = field->type() == FieldDescriptor::TYPE_BYTES;
			auto replacement  = [&](const std::string &value) {
                if (secret || bytes) {
                    return "<" + std::to_string(value.size()) + " bytes>";
                }
                return shorten(value);
			};

			if (field->is_repeated()) {
				for (int i = 0; i < reflection->FieldSize(message, field); ++i) {
					reflection->SetRepeatedString(&message, field, i,
												  replacement(reflection->GetRepeatedString(message, field, i)));
				}
			} else {
				reflection->SetString(&message, field, replacement(reflection->GetString(message, field)));
			}
		}
	}

	bool isSecretSettingsKey(const std::string &key) {
		for (const char *part : { "password", "certificate", "secret", "token", "api_key", "apikey" }) {
			if (key.find(part) != std::string::npos) {
				return true;
			}
		}
		return false;
	}

	/// A JSON value in a single line, cut short.
	QString compactJson(const nlohmann::json &value) {
		return QString::fromStdString(shorten(value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)));
	}

	QString userFlags(const ClientUser *user) {
		QStringList flags;
		if (user->bSelfMute) {
			flags << QStringLiteral("self-mute");
		}
		if (user->bSelfDeaf) {
			flags << QStringLiteral("self-deaf");
		}
		if (user->bMute) {
			flags << QStringLiteral("server-mute");
		}
		if (user->bDeaf) {
			flags << QStringLiteral("server-deaf");
		}
		if (user->bSuppress) {
			flags << QStringLiteral("suppressed");
		}
		if (user->bLocalMute) {
			flags << QStringLiteral("local-mute");
		}
		if (user->bLocalIgnore) {
			flags << QStringLiteral("ignored");
		}
		if (user->volumeMute) {
			flags << QStringLiteral("volume-mute");
		}
		if (user->bListenOnly) {
			flags << QStringLiteral("listen-only");
		} else if (ListenOnly::isActive() && user->uiSession != Global::get().uiSession) {
			flags << QStringLiteral("muted-by-listen-only");
		}
		if (user->temporaryMuteEnd.isValid()) {
			flags << QStringLiteral("muted-until-%1").arg(user->temporaryMuteEnd.toString(Qt::ISODate));
		}
		if (user->voiceProblems.echo) {
			flags << QStringLiteral("echo");
		}
		if (user->voiceProblems.harsh) {
			flags << QStringLiteral("harsh");
		}
		return flags.join(QLatin1Char(','));
	}

	QString userName(const ClientUser *user) { return QStringLiteral("%1[%2]").arg(user->qsName).arg(user->uiSession); }

	QString channelName(const Channel *channel) {
		return channel ? QStringLiteral("%1[%2]").arg(channel->qsName).arg(channel->iId) : QStringLiteral("-");
	}

	/// Memory in MB and CPU time in seconds of this process.
	bool processUsage(double &memoryMb, double &cpuSeconds) {
#if defined(Q_OS_MACOS)
		task_vm_info_data_t info;
		mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
		if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast< task_info_t >(&info), &count) != KERN_SUCCESS) {
			return false;
		}
		memoryMb = static_cast< double >(info.phys_footprint) / (1024.0 * 1024.0);

		rusage usage = {};
		if (getrusage(RUSAGE_SELF, &usage) != 0) {
			return false;
		}
		cpuSeconds = static_cast< double >(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec)
					 + static_cast< double >(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
		return true;
#elif defined(Q_OS_WIN)
		PROCESS_MEMORY_COUNTERS_EX counters = {};
		if (!K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast< PROCESS_MEMORY_COUNTERS * >(&counters),
									 static_cast< DWORD >(sizeof(counters)))) {
			return false;
		}
		memoryMb = static_cast< double >(counters.PrivateUsage) / (1024.0 * 1024.0);

		FILETIME creation, exitTime, kernel, user;
		if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user)) {
			return false;
		}
		auto toSeconds = [](const FILETIME &time) {
			return static_cast< double >((static_cast< quint64 >(time.dwHighDateTime) << 32) | time.dwLowDateTime)
				   / 1e7;
		};
		cpuSeconds = toSeconds(kernel) + toSeconds(user);
		return true;
#else
		(void) memoryMb;
		(void) cpuSeconds;
		return false;
#endif
	}

	template< typename Accumulator > QString pingSummary(const Accumulator &accumulator) {
		const auto count = boost::accumulators::count(accumulator);
		if (count == 0) {
			return QStringLiteral("none");
		}
		return QStringLiteral("%1ms+-%2(n=%3)")
			.arg(boost::accumulators::mean(accumulator), 0, 'f', 1)
			.arg(std::sqrt(boost::accumulators::variance(accumulator)), 0, 'f', 1)
			.arg(static_cast< qulonglong >(count));
	}

	QString deviceList(const QList< audioDevice > &devices) {
		QStringList names;
		for (const audioDevice &device : devices) {
			names << QStringLiteral("'%1'").arg(device.first);
		}
		return names.join(QLatin1String(", "));
	}

	/// Watches the application while the debug log is on.
	class Monitor : public QObject {
	public:
		Monitor() : QObject(qApp) {
			m_timer.setInterval(SNAPSHOT_INTERVAL_MS);
			QObject::connect(&m_timer, &QTimer::timeout, this, &Monitor::tick);

			QObject::connect(qApp, &QGuiApplication::applicationStateChanged, this, [](Qt::ApplicationState appState) {
				if (enabled()) {
					write("app", QStringLiteral("Application state %1").arg(static_cast< int >(appState)));
				}
			});
			QObject::connect(qApp, &QGuiApplication::screenAdded, this, [](QScreen *screen) {
				if (enabled()) {
					write("app", QStringLiteral("Screen added: %1").arg(screen->name()));
				}
			});
			QObject::connect(qApp, &QGuiApplication::screenRemoved, this, [](QScreen *screen) {
				if (enabled()) {
					write("app", QStringLiteral("Screen removed: %1").arg(screen->name()));
				}
			});
		}

		void update() {
			if (enabled() && !m_timer.isActive()) {
				m_lastSettings = redactSettings(nlohmann::json(Global::get().s));
				m_lastUsers.clear();
				m_sinceTick.start();
				m_timer.start();
				write("audio", audioDevices());
				snapshot();
			} else if (!enabled()) {
				m_timer.stop();
			}
		}

		void snapshot() {
			qint64 wallMs = 0;
			if (m_wall.isValid()) {
				wallMs = m_wall.restart();
			} else {
				m_wall.start();
			}

			QStringList parts;

			const ServerHandlerPtr sh = Global::get().sh;
			if (sh && sh->isConnected()) {
				QString host, user, password;
				unsigned short port = 0;
				sh->getConnectionInfo(host, port, user, password);
				parts << QStringLiteral("server=%1:%2").arg(host).arg(port);
				if (NetworkConfig::TcpModeEnabled()) {
					parts << QStringLiteral("forced-tcp");
				}
				parts << QStringLiteral("udp_ping=%1").arg(pingSummary(sh->accUDP));
				parts << QStringLiteral("tcp_ping=%1").arg(pingSummary(sh->accTCP));
				parts << QStringLiteral("tcp_pings_in_flight=%1").arg(sh->iInFlightTCPPings);
				if (sh->csCrypt) {
					const auto &local  = sh->csCrypt->m_statsLocal;
					const auto &remote = sh->csCrypt->m_statsRemote;
					parts << QStringLiteral("from_server(good/late/lost/resync)=%1/%2/%3/%4")
								 .arg(local.good)
								 .arg(local.late)
								 .arg(local.lost)
								 .arg(local.resync);
					parts << QStringLiteral("to_server=%1/%2/%3/%4")
								 .arg(remote.good)
								 .arg(remote.late)
								 .arg(remote.lost)
								 .arg(remote.resync);
				}
			} else {
				parts << QStringLiteral("not-connected");
			}

			{
				QReadLocker lock(&ClientUser::c_qrwlUsers);
				parts << QStringLiteral("users=%1").arg(ClientUser::c_qmUsers.size());
			}

			if (const ClientUser *self = ClientUser::get(Global::get().uiSession)) {
				parts << QStringLiteral("self=%1").arg(userName(self));
				parts << QStringLiteral("channel=%1").arg(channelName(self->cChannel));
				parts << QStringLiteral("flags=%1").arg(userFlags(self));
			}

			const Settings &s = Global::get().s;
			parts << QStringLiteral("transmit=%1").arg(static_cast< int >(s.atTransmit));
			if (const AudioInputPtr ai = Global::get().ai) {
				parts << QStringLiteral("input=%1 talking=%2 mic_peak=%3dB speaker_peak=%4dB speech=%5 bitrate=%6")
							 .arg(s.qsAudioInput)
							 .arg(ai->isTransmitting() ? 1 : 0)
							 .arg(static_cast< double >(ai->dPeakMic), 0, 'f', 1)
							 .arg(static_cast< double >(ai->dPeakSpeaker), 0, 'f', 1)
							 .arg(static_cast< double >(ai->fSpeechProb), 0, 'f', 2)
							 .arg(ai->iBitrate);
			} else {
				parts << QStringLiteral("input=none");
			}
			parts << QStringLiteral("output=%1").arg(Global::get().ao ? s.qsAudioOutput : QStringLiteral("none"));

			double memoryMb = 0, cpuSeconds = 0;
			if (processUsage(memoryMb, cpuSeconds)) {
				parts << QStringLiteral("memory=%1MB cpu=%2s").arg(memoryMb, 0, 'f', 1).arg(cpuSeconds, 0, 'f', 1);
				if (wallMs > 0) {
					parts << QStringLiteral("cpu_since_last=%1%")
								 .arg((cpuSeconds - m_lastCpuSeconds) * 100000.0 / static_cast< double >(wallMs), 0,
									  'f', 1);
				}
				m_lastCpuSeconds = cpuSeconds;
			}

			write("state", parts.join(QLatin1Char(' ')));

			writeUsersIfChanged();
			writeSettingsChanges();
		}

	private:
		QTimer m_timer;
		QElapsedTimer m_sinceTick;
		QElapsedTimer m_wall;
		double m_lastCpuSeconds = 0;
		nlohmann::json m_lastSettings;
		QString m_lastUsers;

		void tick() {
			const qint64 elapsed = m_sinceTick.restart();
			if (elapsed > SNAPSHOT_INTERVAL_MS + 15 * 1000) {
				write("app", QStringLiteral("The timer fired %1 s late (the computer may have been asleep)")
								 .arg((elapsed - SNAPSHOT_INTERVAL_MS) / 1000));
			}
			snapshot();
		}

		/// The users one can hear: those in the own channel and in the channels one listens to.
		void writeUsersIfChanged() {
			const ClientUser *self = ClientUser::get(Global::get().uiSession);
			if (!self) {
				return;
			}

			QSet< unsigned int > channels;
			if (self->cChannel) {
				channels.insert(static_cast< unsigned int >(self->cChannel->iId));
			}
			QStringList listenedNames;
			if (Global::get().channelListenerManager) {
				const QSet< unsigned int > listened =
					Global::get().channelListenerManager->getListenedChannelsForUser(self->uiSession);
				channels.unite(listened);
				for (unsigned int id : listened) {
					listenedNames << channelName(Channel::get(id));
				}
				listenedNames.sort();
			}

			QStringList users;
			{
				QReadLocker lock(&ClientUser::c_qrwlUsers);
				for (const ClientUser *user : ClientUser::c_qmUsers) {
					if (user == self || !user->cChannel
						|| !channels.contains(static_cast< unsigned int >(user->cChannel->iId))) {
						continue;
					}
					QString entry       = QStringLiteral("%1 in %2").arg(userName(user), channelName(user->cChannel));
					const QString flags = userFlags(user);
					if (!flags.isEmpty()) {
						entry += QStringLiteral(" (%1)").arg(flags);
					}
					const float volume = user->getLocalVolumeAdjustments();
					if (std::abs(volume - 1.0f) > 0.001f) {
						entry += QStringLiteral(" volume=%1").arg(static_cast< double >(volume), 0, 'f', 2);
					}
					users << entry;
				}
			}
			users.sort();

			const QString text = QStringLiteral("listening to: %1; audible users: %2")
									 .arg(listenedNames.join(QLatin1String(", ")), users.join(QLatin1String("; ")));
			if (text != m_lastUsers) {
				m_lastUsers = text;
				write("users", text);
			}
		}

		void writeSettingsChanges() {
			const nlohmann::json current = redactSettings(nlohmann::json(Global::get().s));
			if (current == m_lastSettings) {
				return;
			}
			for (const nlohmann::json &operation : nlohmann::json::diff(m_lastSettings, current)) {
				const std::string path = operation.value("path", std::string());
				QString line = QStringLiteral("%1 %2").arg(QString::fromStdString(operation.value("op", std::string())),
														   QString::fromStdString(path));
				const nlohmann::json::json_pointer pointer(path);
				if (m_lastSettings.contains(pointer)) {
					line += QStringLiteral(" from %1").arg(compactJson(m_lastSettings.at(pointer)));
				}
				if (operation.contains("value")) {
					line += QStringLiteral(" to %1").arg(compactJson(operation.at("value")));
				}
				write("settings", line);
			}
			m_lastSettings = current;
		}
	};

	Monitor *monitor = nullptr;

	/// Copies the lines of the regular log into the debug log.
	class ForwardingSink : public spdlog::sinks::base_sink< std::mutex > {
	protected:
		void sink_it_(const spdlog::details::log_msg &msg) override {
			if (!enabled()) {
				return;
			}
			const std::string_view payload(msg.payload.data(), msg.payload.size());
			state().logger->log(msg.level, "[log] {}", payload);
		}

		void flush_() override {}
	};

} // namespace

bool setEnabled(bool enable) {
	State &s = state();
	{
		std::lock_guard< std::mutex > lock(s.mutex);
		if (enable == static_cast< bool >(s.fileSink)) {
			return true;
		}

		if (enable) {
			const QString dir = directory();
			QDir().mkpath(dir);
			try {
				// spdlog expects the file name in the native narrow encoding, which isn't UTF-8 on Windows.
				const std::string path =
					mumble::QtUtils::qstring_to_path(QDir(dir).filePath(QStringLiteral("debug.log"))).string();
				s.fileSink = std::make_shared< spdlog::sinks::rotating_file_sink_mt >(path, DEBUG_LOG_FILE_SIZE,
																					  DEBUG_LOG_FILE_COUNT);
			} catch (const std::exception &e) {
				qWarning("DebugLog: Unable to open the debug log in %s: %s", qUtf8Printable(dir), e.what());
				return false;
			}
			s.fileSink->set_pattern("%Y-%m-%d %H:%M:%S.%e [%t] %L %v");
			s.dist->add_sink(s.fileSink);
			detail::enabled = true;
		} else {
			write("debug", QStringLiteral("Debug log stopped"));
			detail::enabled = false;
			s.dist->remove_sink(s.fileSink);
			s.fileSink.reset();
		}
	}

	if (enable) {
		write("debug", QStringLiteral("Debug log started\n%1").arg(systemSummary()));
		write("debug",
			  QStringLiteral("Settings: %1")
				  .arg(QString::fromStdString(redactSettings(nlohmann::json(Global::get().s))
												  .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace))));
	}
	if (monitor) {
		monitor->update();
	}
	return true;
}

void write(const char *category, const QString &message) {
	if (!enabled()) {
		return;
	}
	state().logger->info("[{}] {}", category, message.toStdString());
}

void protoMessage(bool incoming, const google::protobuf::Message &message) {
	if (!enabled()) {
		return;
	}
	const std::string type(message.GetDescriptor()->name());
	if (type == "Ping" || type == "UDPTunnel") {
		return;
	}
	write("proto", QStringLiteral("%1 %2 %3")
					   .arg(QLatin1String(incoming ? "<-" : "->"), QString::fromStdString(type), describe(message)));
}

QString directory() {
#ifdef Q_OS_MACOS
	return QDir::homePath() + QLatin1String("/Library/Logs/") + Branding::name();
#else
	return Global::get().qdBasePath.filePath(QStringLiteral("debug-logs"));
#endif
}

namespace {
	QStringList existingFiles(const QString &path) {
		const QFileInfo info(path);
		const QString pattern = info.completeBaseName() + QLatin1String("*.") + info.suffix();
		QStringList files;
		for (const QFileInfo &file : QDir(info.absolutePath()).entryInfoList({ pattern }, QDir::Files, QDir::Time)) {
			files << file.absoluteFilePath();
		}
		return files;
	}
} // namespace

QStringList files() {
	return existingFiles(QDir(directory()).filePath(QStringLiteral("debug.log")));
}

QString regularLogPath() {
#ifdef Q_OS_MACOS
	return QDir::homePath() + QLatin1String("/Library/Logs/Mumble.log");
#else
	return Global::get().qdBasePath.filePath(QLatin1String("Console.txt"));
#endif
}

QStringList regularLogFiles() {
	return existingFiles(regularLogPath());
}

spdlog::sink_ptr forwardingSink() {
	return std::make_shared< ForwardingSink >();
}

void startMonitor() {
	if (!monitor) {
		monitor = new Monitor();
	}
	monitor->update();
}

void writeSnapshot() {
	if (monitor && enabled()) {
		monitor->snapshot();
	}
}

QString systemSummary() {
	QStringList lines;
	lines << QStringLiteral("Version: %1 %2 (%3)")
				 .arg(Branding::name(), Version::getRelease(), QSysInfo::buildCpuArchitecture());
	lines << QStringLiteral("System: %1, kernel %2 %3, CPU %4")
				 .arg(QSysInfo::prettyProductName(), QSysInfo::kernelType(), QSysInfo::kernelVersion(),
					  QSysInfo::currentCpuArchitecture());
	lines << QStringLiteral("Qt: %1").arg(QString::fromLatin1(qVersion()));
	lines << QStringLiteral("Locale: %1, UI language setting '%2'")
				 .arg(QLocale::system().name(), Global::get().s.qsLanguage);
	for (const QScreen *screen : QGuiApplication::screens()) {
		lines << QStringLiteral("Screen: %1 %2x%3 at %4,%5 scale %6")
					 .arg(screen->name())
					 .arg(screen->geometry().width())
					 .arg(screen->geometry().height())
					 .arg(screen->geometry().x())
					 .arg(screen->geometry().y())
					 .arg(screen->devicePixelRatio());
	}
	lines << QStringLiteral("Settings file: %1").arg(Global::get().s.settingsLocation);
	lines << QStringLiteral("Regular log: %1").arg(regularLogPath());
	lines << QStringLiteral("Debug log: %1").arg(directory());
	return lines.join(QLatin1Char('\n'));
}

QString audioDevices() {
	QStringList lines;
	if (AudioInputRegistrar::qmNew) {
		for (AudioInputRegistrar *registrar : *AudioInputRegistrar::qmNew) {
			if (registrar->name == Global::get().s.qsAudioInput) {
				lines << QStringLiteral("Input devices (%1): %2")
							 .arg(registrar->name, deviceList(registrar->getDeviceChoices()));
			}
		}
	}
	if (AudioOutputRegistrar::qmNew) {
		for (AudioOutputRegistrar *registrar : *AudioOutputRegistrar::qmNew) {
			if (registrar->name == Global::get().s.qsAudioOutput) {
				lines << QStringLiteral("Output devices (%1): %2")
							 .arg(registrar->name, deviceList(registrar->getDeviceChoices()));
			}
		}
	}
	return lines.join(QLatin1Char('\n'));
}

QString describe(const google::protobuf::Message &message) {
	std::unique_ptr< google::protobuf::Message > copy(message.New());
	copy->CopyFrom(message);
	redactProto(*copy);

	google::protobuf::TextFormat::Printer printer;
	printer.SetSingleLineMode(true);
	printer.SetUseUtf8StringEscaping(true);
	std::string text;
	if (!printer.PrintToString(*copy, &text)) {
		return QStringLiteral("<unprintable %1>")
			.arg(QString::fromStdString(std::string(message.GetDescriptor()->name())));
	}
	while (!text.empty() && text.back() == ' ') {
		text.pop_back();
	}
	return QString::fromStdString(text);
}

nlohmann::json redactSettings(const nlohmann::json &settings) {
	if (settings.is_array()) {
		nlohmann::json result = nlohmann::json::array();
		for (const nlohmann::json &item : settings) {
			result.push_back(redactSettings(item));
		}
		return result;
	}
	if (!settings.is_object()) {
		return settings;
	}

	nlohmann::json result = nlohmann::json::object();
	for (auto it = settings.begin(); it != settings.end(); ++it) {
		if (isSecretSettingsKey(it.key())) {
			const bool empty = it->is_null() || (it->is_string() && it->get< std::string >().empty());
			result[it.key()] = empty ? "" : "<hidden>";
		} else {
			result[it.key()] = redactSettings(*it);
		}
	}
	return result;
}

} // namespace DebugLog
