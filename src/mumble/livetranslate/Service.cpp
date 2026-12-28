// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Service.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QRandomGenerator>
#include <QtCore/QSaveFile>

#include <algorithm>

namespace LiveTranslate {

namespace {
	constexpr int TICK_MS                    = 100;
	constexpr int STATUS_INTERVAL_MS         = 500;
	constexpr int DEFAULT_PORT               = 8766;
	constexpr int MAX_LANES                  = 4;
	constexpr int WARNING_MS                 = 15 * 1000;
	constexpr int MAX_UTTERANCE_MS           = 20 * 1000;
	constexpr qsizetype MAX_CAPTIONS         = 300;
	constexpr qint64 MAX_WAITING_SECONDS     = 30;
	constexpr qint64 SPEAKER_EXPIRATION_MS   = 60 * 1000;
	constexpr qint64 BYTES_PER_SAMPLE        = 2;
	constexpr qint64 OUTPUT_BYTES_PER_SECOND = 24000 * BYTES_PER_SAMPLE;

	const QString CONFIG_FILE = QStringLiteral("live_translate.json");

	QJsonObject toJson(const Caption &caption) {
		return { { "id", QString::number(caption.id) },
				 { "session", static_cast< qint64 >(caption.session) },
				 { "speaker", caption.speaker },
				 { "start", caption.start },
				 { "source", caption.source },
				 { "target", caption.target },
				 { "final", caption.final } };
	}

	QJsonObject defaultConfig() {
		return { { "provider", "gemini" },
				 { "providers", QJsonObject() },
				 { "myLanguage", "zh-CN" },
				 { "otherLanguage", "en" },
				 { "direction", "toMine" },
				 { "wantAudio", false },
				 { "lanes", 2 },
				 { "threshold", 0.004 },
				 { "eveTerms", true },
				 { "customTerms", "" },
				 { "startWithClient", false },
				 { "port", DEFAULT_PORT } };
	}
} // namespace

Service::Service(const QDir &directory, Environment environment, QObject *parent)
	: QObject(parent), m_directory(directory), m_environment(std::move(environment)) {
	loadConfig();

	m_timer.setInterval(TICK_MS);
	connect(&m_timer, &QTimer::timeout, this, &Service::tick);
}

Service::~Service() {
	m_running = false;
}

QUrl Service::open() {
	if (!m_server) {
		m_server = std::make_unique< WebServer >(
			m_config["token"].toString().toLatin1(),
			[this](const QByteArray &method, const QByteArray &path, const QJsonObject &body) {
				return handleRequest(method, path, body);
			});
	}
	if (!m_server->isListening() && !m_server->listen(static_cast< quint16 >(m_config["port"].toInt(DEFAULT_PORT)))) {
		return {};
	}
	m_timer.start();
	return m_server->url();
}

bool Service::startsWithClient() const {
	return m_config["startWithClient"].toBool();
}

void Service::addAudio(quint32 session, unsigned int sampleRate, const float *pcm, unsigned int frames,
					   unsigned int channels) {
	if (m_running.load(std::memory_order_relaxed) && session != 0) {
		m_tap.push(session, sampleRate, pcm, frames, channels);
	}
}

void Service::loadConfig() {
	m_config = defaultConfig();

	QFile file(m_directory.filePath(CONFIG_FILE));
	if (file.open(QIODevice::ReadOnly)) {
		const QJsonObject stored = QJsonDocument::fromJson(file.readAll()).object();
		for (auto it = stored.begin(); it != stored.end(); ++it) {
			if (it.key() == QLatin1String("token") || it.value().type() == m_config.value(it.key()).type()) {
				m_config[it.key()] = it.value();
			}
		}
	}
	if (!Protocol::provider(m_config["provider"].toString())) {
		m_config["provider"] = defaultConfig()["provider"];
	}

	if (m_config["token"].toString().isEmpty()) {
		QByteArray token(24, Qt::Uninitialized);
		QRandomGenerator::system()->fillRange(reinterpret_cast< quint32 * >(token.data()), token.size() / 4);
		m_config["token"] = QString::fromLatin1(token.toBase64(QByteArray::Base64UrlEncoding));
		saveConfig();
	}
}

void Service::saveConfig() const {
	QSaveFile file(m_directory.filePath(CONFIG_FILE));
	if (!file.open(QIODevice::WriteOnly)) {
		qWarning("LiveTranslate: Unable to save the configuration: %s", qUtf8Printable(file.errorString()));
		return;
	}
	// The file contains the API keys
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	file.write(QJsonDocument(m_config).toJson());
	if (!file.commit()) {
		qWarning("LiveTranslate: Unable to save the configuration: %s", qUtf8Printable(file.errorString()));
	}
}

void Service::updateConfig(const QJsonObject &changes) {
	static const QStringList plainKeys = { "myLanguage", "otherLanguage", "direction",   "wantAudio",      "lanes",
										   "threshold",  "eveTerms",      "customTerms", "startWithClient" };
	for (const QString &key : plainKeys) {
		// A value of the wrong type would silently turn into its default later on
		if (changes.contains(key) && changes[key].type() == m_config[key].type()) {
			m_config[key] = changes[key];
		}
	}

	if (Protocol::provider(changes["provider"].toString())) {
		m_config["provider"] = changes["provider"];
	}

	// Another page might have selected a different provider in the meantime
	const QJsonObject settings = changes["settings"].toObject();
	const QString provider     = Protocol::provider(settings["provider"].toString()) ? settings["provider"].toString()
																				 : m_config["provider"].toString();
	QJsonObject providers = m_config["providers"].toObject();
	QJsonObject current   = providers[provider].toObject();
	for (const char *key : { "apiKey", "baseUrl", "model", "voice" }) {
		if (settings[QLatin1String(key)].isString()) {
			current[QLatin1String(key)] = settings[QLatin1String(key)].toString().trimmed();
		}
	}
	if (settings["betaFormat"].isBool()) {
		current["betaFormat"] = settings["betaFormat"];
	}
	providers[provider]   = current;
	m_config["providers"] = providers;

	if (m_config["direction"].toString() == QLatin1String("both")
		&& !Protocol::capabilities(m_config["provider"].toString(), model()).bidirectional) {
		m_config["direction"] = "toMine";
	}

	saveConfig();
}

QString Service::providerSetting(const char *key) const {
	return m_config["providers"].toObject()[m_config["provider"].toString()].toObject()[QLatin1String(key)].toString();
}

QString Service::model() const {
	const QString model = providerSetting("model");
	return model.isEmpty() ? Protocol::provider(m_config["provider"].toString())->models.first() : model;
}

int Service::maxLanes() const {
	return qBound(1, m_config["lanes"].toInt(), MAX_LANES);
}

PromptOptions Service::promptOptions() const {
	PromptOptions options;
	const QString direction = m_config["direction"].toString();
	options.direction       = direction == QLatin1String("both")
							? Direction::Both
							: direction == QLatin1String("toOther") ? Direction::ToOther : Direction::ToMine;
	options.myLanguage    = m_config["myLanguage"].toString();
	options.otherLanguage = m_config["otherLanguage"].toString();
	options.eveTerms      = m_config["eveTerms"].toBool();
	options.customTerms   = m_config["customTerms"].toString();
	return options;
}

SessionConfig Service::sessionConfig() const {
	const PromptOptions options = promptOptions();

	SessionConfig config;
	config.provider       = m_config["provider"].toString();
	config.model          = model();
	config.baseUrl        = providerSetting("baseUrl");
	config.apiKey         = providerSetting("apiKey");
	config.voice          = providerSetting("voice");
	config.betaFormat     = m_config["providers"].toObject()[config.provider].toObject()["betaFormat"].toBool();
	config.wantAudio      = m_config["wantAudio"].toBool();
	config.targetLanguage = targetLanguage(options);
	config.instructions   = buildPrompt(options);
	config.phrases        = glossary(options);
	if (config.baseUrl.isEmpty()) {
		config.baseUrl = Protocol::provider(config.provider)->baseUrl;
	}
	return config;
}

WebServer::Response Service::handleRequest(const QByteArray &method, const QByteArray &path, const QJsonObject &body) {
	if (method == "GET" && path == "/api/state") {
		return { 200, state() };
	}
	if (method != "POST") {
		return { 405, {} };
	}

	if (path == "/api/config") {
		const SessionConfig oldConfig = sessionConfig();
		const QJsonValue oldThreshold = m_config["threshold"];
		updateConfig(body);
		if (m_running
			&& (sessionConfig() != oldConfig || m_config["threshold"] != oldThreshold || m_lanes.size() > maxLanes())) {
			start();
		}
	} else if (path == "/api/start") {
		start();
	} else if (path == "/api/stop") {
		stop();
	} else if (path == "/api/clear") {
		m_captions.clear();
	} else {
		return { 404, {} };
	}

	// All pages follow the events, including the one that sent the request
	broadcastState();
	return { 200, {} };
}

QJsonObject Service::state() const {
	QJsonObject config = m_config;
	config.remove(QLatin1String("token"));

	// The page never gets to see the keys
	QJsonObject providers;
	const QJsonObject stored = m_config["providers"].toObject();
	for (auto it = stored.begin(); it != stored.end(); ++it) {
		QJsonObject settings = it.value().toObject();
		settings["hasKey"]   = !settings.take(QLatin1String("apiKey")).toString().isEmpty();
		providers[it.key()]  = settings;
	}
	config["providers"] = providers;

	QJsonArray available;
	for (const ProviderInfo &info : Protocol::providers()) {
		available << QJsonObject{ { "id", info.id },           { "name", info.name },
								  { "baseUrl", info.baseUrl }, { "models", QJsonArray::fromStringList(info.models) },
								  { "keyUrl", info.keyUrl },   { "needsKey", info.needsKey } };
	}

	const Capabilities capabilities = Protocol::capabilities(m_config["provider"].toString(), model());

	QJsonArray captions;
	for (const Caption &caption : m_captions) {
		captions << toJson(caption);
	}

	return { { "type", "state" },
			 { "config", config },
			 { "available", available },
			 { "model", model() },
			 { "capabilities", QJsonObject{ { "bidirectional", capabilities.bidirectional },
											{ "glossary", capabilities.glossary },
											{ "textOnly", capabilities.textOnly },
											{ "voice", capabilities.voice },
											{ "regions", capabilities.regions } } },
			 { "captions", captions },
			 { "status", status() },
			 { "statistics", statistics() } };
}

QJsonObject Service::status() const {
	static const QHash< State, QString > names = { { State::Idle, "idle" },
												   { State::Connecting, "connecting" },
												   { State::Running, "running" },
												   { State::Error, "error" } };
	QJsonArray speaking;
	for (const auto &[session, speaker] : m_speakers) {
		if (speaker.stream->isSpeaking()) {
			speaking << m_environment.speakerName(session);
		}
	}
	return { { "type", "status" },
			 { "state", names.value(m_state) },
			 { "message", m_message },
			 { "connected", m_environment.isConnected() },
			 { "deafened", m_environment.isDeafened() },
			 { "speaking", speaking } };
}

QJsonObject Service::statistics() const {
	const double inputSeconds =
		m_inputRate ? static_cast< double >(m_sentBytes) / static_cast< double >(m_inputRate * BYTES_PER_SAMPLE) : 0;
	const double outputSeconds =
		static_cast< double >(m_receivedBytes) / static_cast< double >(OUTPUT_BYTES_PER_SECOND);
	const Pricing pricing = Protocol::pricing(m_config["provider"].toString(), model());
	return { { "type", "statistics" },
			 { "seconds", inputSeconds },
			 { "cost", (inputSeconds * pricing.input + outputSeconds * pricing.output) / 60 },
			 { "hasPrice", pricing.input > 0 },
			 { "skipped", m_skipped } };
}

void Service::start() {
	stop();

	const SessionConfig config = sessionConfig();
	const ProviderInfo *info   = Protocol::provider(config.provider);
	if (info->needsKey && config.apiKey.isEmpty()) {
		setState(State::Error, tr("Enter the API key for %1 first").arg(info->name));
		return;
	}
	const QUrl url(config.baseUrl);
	if (!url.isValid() || url.host().isEmpty()
		|| (url.scheme() != QLatin1String("ws") && url.scheme() != QLatin1String("wss"))) {
		setState(State::Error, tr("The address has to start with ws:// or wss://"));
		return;
	}

	const std::unique_ptr< Protocol > protocol = Protocol::create(config);
	m_inputRate                                = protocol->inputRate();
	m_maxUtteranceMs                           = protocol->isStreaming() ? 0 : MAX_UTTERANCE_MS;
	m_wasAccepted                              = false;
	m_lastAttended                             = QDateTime::currentMSecsSinceEpoch();
	m_sentBytes                                = 0;
	m_receivedBytes                            = 0;
	m_skipped                                  = 0;

	// Discard what is left from the previous run
	AudioTap::Block block;
	while (m_tap.pop(block)) {
	}

	setState(State::Connecting);
	// Connecting right away reveals problems before somebody speaks
	createLane()->connectToService();
	m_running = true;
}

void Service::stop() {
	m_running = false;
	removeLanes();
	m_waiting.clear();
	m_speakers.clear();
	setState(State::Idle);
}

void Service::setState(State state, const QString &message) {
	m_state        = state;
	m_message      = message;
	m_messageUntil = 0;
}

void Service::showWarning(const QString &message) {
	m_message      = message;
	m_messageUntil = QDateTime::currentMSecsSinceEpoch() + WARNING_MS;
}

void Service::updateState(qint64 now) {
	if (m_messageUntil > 0 && now >= m_messageUntil) {
		m_message.clear();
		m_messageUntil = 0;
	}
	if (!m_running) {
		return;
	}

	// A lane that isn't connected because it isn't needed at the moment is fine, too
	const bool isWorking = m_wasAccepted && std::any_of(m_lanes.begin(), m_lanes.end(), [](const Lane *lane) {
							   return lane->isReady() || !lane->hasFailed();
						   });
	m_state              = isWorking ? State::Running : State::Connecting;
}

void Service::broadcastState() {
	m_server->broadcast(state());
	// Whatever follows must not be compared to something that was sent earlier
	m_lastStatus     = {};
	m_lastStatistics = {};
}

Lane *Service::createLane() {
	Lane *lane = new Lane(sessionConfig(), this);
	m_lanes.append(lane);

	connect(lane, &Lane::ready, this, [this]() { m_wasAccepted = true; });
	connect(lane, &Lane::warning, this, &Service::showWarning);
	connect(lane, &Lane::audioSent, this, [this](qsizetype bytes) { m_sentBytes += bytes; });
	connect(lane, &Lane::captionChanged, this, &Service::handleCaption);
	connect(lane, &Lane::audioReceived, this, [this](quint64 captionID, const QByteArray &pcm) {
		m_receivedBytes += pcm.size();
		m_server->broadcast({ { "type", "audio" },
							  { "caption", QString::number(captionID) },
							  { "pcm", QString::fromLatin1(pcm.toBase64()) } });
	});
	connect(lane, &Lane::failed, this,
			[this, lane](const QString &reason, bool rejected) { handleFailure(lane, reason, rejected); });
	return lane;
}

void Service::removeLanes() {
	for (Lane *lane : m_lanes) {
		lane->disconnect(this);
		// Might be called by a signal of the lane
		lane->deleteLater();
	}
	m_lanes.clear();

	// Nothing is going to complete these anymore
	for (Caption &caption : m_captions) {
		if (!caption.final) {
			caption.final = true;
			m_server->broadcast({ { "type", "caption" }, { "caption", toJson(caption) } });
		}
	}
}

void Service::handleFailure(Lane *lane, const QString &reason, bool rejected) {
	qWarning("LiveTranslate: %s", qUtf8Printable(reason));

	if (rejected && !m_wasAccepted) {
		stop();
		setState(State::Error, reason);
		return;
	}
	showWarning(reason);

	for (auto &entry : m_speakers) {
		const std::shared_ptr< Utterance > &utterance = entry.second.utterance;
		if (utterance && utterance->lane == lane) {
			// Continue with what is still to come
			utterance->lane = nullptr;
			m_waiting.prepend(utterance);
		}
	}
}

void Service::handleCaption(const Caption &caption) {
	const bool isEmpty = caption.final && caption.source.trimmed().isEmpty() && caption.target.trimmed().isEmpty();

	for (qsizetype i = m_captions.size() - 1; i >= 0; --i) {
		if (m_captions[i].id == caption.id) {
			if (isEmpty) {
				m_captions.removeAt(i);
			} else {
				m_captions[i] = caption;
			}
			m_server->broadcast({ { "type", "caption" }, { "caption", toJson(caption) } });
			return;
		}
	}
	if (isEmpty) {
		return;
	}

	m_captions.append(caption);
	if (m_captions.size() > MAX_CAPTIONS) {
		m_captions.removeFirst();
	}
	m_server->broadcast({ { "type", "caption" }, { "caption", toJson(caption) } });
}

void Service::tick() {
	const qint64 now = QDateTime::currentMSecsSinceEpoch();

	if (m_running) {
		AudioTap::Block block;
		while (m_tap.pop(block)) {
			Speaker &speaker = m_speakers[block.session];
			if (!speaker.stream) {
				speaker.stream = std::make_unique< SpeechStream >(
					m_inputRate, static_cast< float >(m_config["threshold"].toDouble()), m_maxUtteranceMs);
			}
			process(block.session, speaker.stream->push(block.samples, block.sampleRate, now), now);
		}
		for (auto it = m_speakers.begin(); it != m_speakers.end();) {
			process(it->first, it->second.stream->poll(now), now);
			it = now - it->second.stream->lastAudio() > SPEAKER_EXPIRATION_MS ? m_speakers.erase(it) : std::next(it);
		}

		assignLanes(now);
		connectLanes(now);
		dropWaiting(now);
		for (Lane *lane : m_lanes) {
			lane->poll(now);
		}

		if (m_server->hasListeners()) {
			m_lastAttended = now;
		} else if (now - m_lastAttended >= m_environment.unattendedMs) {
			stop();
			setState(State::Idle, tr("Stopped because no page was open"));
		}
	}

	updateState(now);
	broadcastStatus(now);
}

void Service::process(quint32 session, const SpeechStream::Result &result, qint64 now) {
	std::shared_ptr< Utterance > &utterance = m_speakers[session].utterance;

	if (result.started) {
		utterance          = std::make_shared< Utterance >();
		utterance->session = session;
		utterance->speaker = m_environment.speakerName(session);
		utterance->start   = now;
		m_waiting.append(utterance);
	}
	if (!utterance) {
		return;
	}

	if (utterance->lane) {
		utterance->lane->write(result.pcm);
	} else {
		utterance->pcm += result.pcm;
	}

	if (result.ended) {
		utterance->ended = true;
		if (utterance->lane) {
			utterance->lane->end();
		}
		utterance.reset();
	}
}

void Service::assignLanes(qint64 now) {
	while (!m_waiting.isEmpty()) {
		const std::shared_ptr< Utterance > utterance = m_waiting.first();

		Lane *best         = nullptr;
		int bestPreference = 0;
		bool canExpand     = m_lanes.size() < maxLanes();
		for (Lane *lane : m_lanes) {
			if (!lane->isReady()) {
				canExpand |= !lane->hasFailed();
				continue;
			}
			if (!lane->isIdle()) {
				continue;
			}
			// Staying with the same speaker lets the service make use of the context. Text that arrives late might be
			// mistaken for that of another speaker.
			const int preference = lane->session() == utterance->session ? 3 : lane->isSettled(now) ? 2 : 1;
			if (preference > bestPreference) {
				best           = lane;
				bestPreference = preference;
			}
		}
		if (!best || (bestPreference == 1 && canExpand)) {
			break;
		}

		m_waiting.removeFirst();
		best->begin(utterance->session, utterance->speaker, utterance->start);
		best->write(utterance->pcm);
		utterance->pcm.clear();
		if (utterance->ended) {
			best->end();
		} else {
			utterance->lane = best;
		}
	}
}

void Service::connectLanes(qint64 now) {
	// Without a working lane, keep trying in order to notice when the service is available again
	const bool isUnavailable = std::all_of(m_lanes.begin(), m_lanes.end(),
										   [](const Lane *lane) { return !lane->isReady() && lane->hasFailed(); });
	qsizetype needed         = qMax< qsizetype >(m_waiting.size(), isUnavailable ? 1 : 0);

	for (Lane *lane : m_lanes) {
		if (lane->isConnecting()) {
			--needed;
		}
	}
	for (Lane *lane : m_lanes) {
		if (needed > 0 && !lane->isReady() && !lane->isConnecting() && !lane->isBackingOff(now)) {
			lane->connectToService();
			--needed;
		}
	}
	while (needed > 0 && m_lanes.size() < maxLanes() && !isUnavailable) {
		createLane()->connectToService();
		--needed;
	}
}

void Service::dropWaiting(qint64 now) {
	// A translation that is far behind is of no use
	m_skipped += static_cast< int >(m_waiting.removeIf([now](const std::shared_ptr< Utterance > &utterance) {
		return utterance->ended && now - utterance->start > MAX_WAITING_SECONDS * 1000;
	}));

	qint64 waitingBytes = 0;
	for (qsizetype i = m_waiting.size() - 1; i >= 0; --i) {
		waitingBytes += m_waiting[i]->pcm.size();
		if (waitingBytes > MAX_WAITING_SECONDS * m_inputRate * BYTES_PER_SAMPLE) {
			m_waiting[i]->pcm.clear();
			if (m_waiting[i]->ended) {
				m_waiting.removeAt(i);
			}
			++m_skipped;
		}
	}
}

void Service::broadcastStatus(qint64 now) {
	if (!m_server->hasListeners() || now - m_lastBroadcast < STATUS_INTERVAL_MS) {
		return;
	}
	m_lastBroadcast = now;

	const QJsonObject currentStatus = status();
	if (currentStatus != m_lastStatus) {
		m_lastStatus = currentStatus;
		m_server->broadcast(currentStatus);
	}
	const QJsonObject currentStatistics = statistics();
	if (currentStatistics != m_lastStatistics) {
		m_lastStatistics = currentStatistics;
		m_server->broadcast(currentStatistics);
	}
}

} // namespace LiveTranslate
