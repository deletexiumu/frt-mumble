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
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace LiveTranslate {

namespace {
	constexpr int TICK_MS            = 100;
	constexpr int STATUS_INTERVAL_MS = 500;
	constexpr int DEFAULT_PORT       = 8766;
	constexpr int MAX_LANES          = 4;
	constexpr int MODELS_TIMEOUT_MS  = 10 * 1000;
	constexpr int WARNING_MS         = 15 * 1000;
	constexpr qsizetype MAX_CAPTIONS = 300;

	constexpr int MAX_CAPTURE_MS = 60 * 1000;
	/// The audio of the last moments is still on its way when the button is released
	constexpr int CAPTURE_TAIL_MS = 200;
	constexpr int HOLD_TICKS      = 3000 / TICK_MS;

	const QString CONFIG_FILE = QStringLiteral("live_translate.json");

	QJsonObject toJson(const Caption &caption) {
		return { { "id", QString::number(caption.id) },
				 { "session", static_cast< qint64 >(caption.session) },
				 { "speaker", caption.speaker },
				 { "own", caption.session == OWN_SESSION },
				 { "language", caption.language },
				 { "start", caption.start },
				 { "source", caption.source },
				 { "target", caption.target },
				 { "final", caption.final },
				 { "edited", caption.edited } };
	}

	bool isSameService(const SessionConfig &a, const SessionConfig &b) {
		return a.provider == b.provider && a.baseUrl == b.baseUrl && a.apiKey == b.apiKey;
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
				 { "speakLanguage", "en" },
				 { "port", DEFAULT_PORT } };
	}
} // namespace

Service::Service(const QDir &directory, Environment environment, QObject *parent)
	: QObject(parent), m_directory(directory), m_environment(std::move(environment)) {
	loadConfig();

	m_network = new QNetworkAccessManager(this);
	m_timer.setInterval(TICK_MS);
	connect(&m_timer, &QTimer::timeout, this, &Service::tick);
}

Service::~Service() {
	m_running = false;
	if (m_isCapturing) {
		m_environment.captureMicrophone(false);
	}
	if (m_isSuppressed) {
		m_environment.suppressTransmission(false);
	}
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

void Service::addMicrophone(unsigned int sampleRate, const short *pcm, unsigned int frames) {
	if (m_isCapturing.load(std::memory_order_relaxed)) {
		m_microphone.push(OWN_SESSION, sampleRate, pcm, frames, 1, 1.0f / 32768.0f);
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
	static const QStringList plainKeys = { "myLanguage",      "otherLanguage", "direction", "wantAudio",
										   "lanes",           "threshold",     "eveTerms",  "customTerms",
										   "startWithClient", "speakLanguage" };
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
	return sessionConfig(promptOptions());
}

SessionConfig Service::ownSessionConfig(const QString &language) const {
	PromptOptions options = promptOptions();
	options.direction     = Direction::ToOther;

	if (language != options.otherLanguage) {
		options.otherLanguage      = language;
		options.customTranslations = false;
	}

	SessionConfig config = sessionConfig(options);
	config.model         = Protocol::ownSpeechModel(config.provider, config.model);
	// The user might want to play the translation to somebody
	config.wantAudio = true;
	return config;
}

SessionConfig Service::sessionConfig(const PromptOptions &options) const {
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
		const QJsonObject oldValues   = m_config;
		updateConfig(body);
		if (!isSameService(sessionConfig(), oldConfig)) {
			m_models.clear();
		}
		if (m_running
			&& (sessionConfig() != oldConfig || m_config["threshold"] != oldValues["threshold"]
				|| m_config["lanes"] != oldValues["lanes"])) {
			start();
		}
	} else if (path == "/api/start") {
		start();
	} else if (path == "/api/stop") {
		stop();
	} else if (path == "/api/models") {
		// The result follows as an event
		fetchModels();
		return { 200, {} };
	} else if (path == "/api/speak") {
		if (!body["active"].toBool()) {
			release();
		} else if (m_holdTicks > 0) {
			hold();
			return { 200, {} };
		} else {
			hold();
		}
	} else if (path == "/api/retranslate") {
		retranslate(body["id"].toString().toULongLong(), body["source"].toString().trimmed());
	} else if (path == "/api/edit") {
		editTranslation(body["id"].toString().toULongLong(), body["target"].toString().trimmed());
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

	const SessionConfig own = ownSessionConfig(m_config["speakLanguage"].toString());

	QJsonArray captions;
	for (const Caption &caption : m_captions) {
		captions << toJson(caption);
	}

	return { { "type", "state" },
			 { "config", config },
			 { "available", available },
			 { "model", model() },
			 { "models", QJsonArray::fromStringList(m_models) },
			 { "ownModel", own.model },
			 { "canRetranslate", !Protocol::create(own)->translateText(QStringLiteral("x")).isEmpty() },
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
	const QStringList speaking                 = m_interpreter ? m_interpreter->speaking() : QStringList();
	return { { "type", "status" },
			 { "state", names.value(m_state) },
			 { "message", m_message },
			 { "connected", m_environment.isConnected() },
			 { "deafened", m_environment.isDeafened() },
			 { "capturing", m_isCapturing.load() },
			 { "speaking", QJsonArray::fromStringList(speaking) } };
}

QJsonObject Service::statistics() const {
	const Pricing pricing = Protocol::pricing(m_config["provider"].toString(), model());
	return { { "type", "statistics" },
			 { "seconds", m_sentSeconds },
			 { "cost", m_cost },
			 { "hasPrice", pricing.input > 0 },
			 { "skipped", m_skipped } };
}

void Service::fetchModels() {
	const SessionConfig config = sessionConfig();
	if (!findProblem(config).isEmpty()) {
		return;
	}

	const QUrl url = Protocol::modelsUrl(config);
	QNetworkRequest request(url);
	request.setTransferTimeout(MODELS_TIMEOUT_MS);
	// The key must not be passed on to another server
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
	for (const auto &header : Protocol::create(config)->headers()) {
		request.setRawHeader(header.first, header.second);
	}

	m_network->setProxy(WebSocketClient::findProxy(url));
	QNetworkReply *reply = m_network->get(request);
	connect(reply, &QNetworkReply::finished, this, [this, reply, config]() {
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError) {
			qWarning("LiveTranslate: Unable to get the list of models: %s", qUtf8Printable(reply->errorString()));
			return;
		}
		if (isSameService(sessionConfig(), config)) {
			m_models = Protocol::parseModels(config.provider, reply->readAll());
			broadcastState();
		}
	});
}

void Service::start() {
	stop();

	const SessionConfig config = sessionConfig();
	const QString problem      = findProblem(config);
	if (!problem.isEmpty()) {
		setState(State::Error, problem);
		return;
	}

	m_sentSeconds  = 0;
	m_cost         = 0;
	m_skipped      = 0;
	m_lastAttended = QDateTime::currentMSecsSinceEpoch();

	// Discard what is left from the previous run
	AudioTap::Block block;
	while (m_tap.pop(block)) {
	}

	Interpreter::Options options;
	options.maxLanes      = qBound(1, m_config["lanes"].toInt(), MAX_LANES);
	options.threshold     = static_cast< float >(m_config["threshold"].toDouble());
	options.keepAvailable = true;

	m_interpreter = createInterpreter(config, options);
	connect(m_interpreter, &Interpreter::rejected, this, [this](const QString &reason) {
		stop();
		setState(State::Error, reason);
	});
	// Connecting right away reveals problems before somebody speaks
	m_interpreter->connectToService();

	setState(State::Connecting);
	m_running = true;
}

QString Service::findProblem(const SessionConfig &config) const {
	const ProviderInfo *info = Protocol::provider(config.provider);
	if (info->needsKey && config.apiKey.isEmpty()) {
		return tr("Enter the API key for %1 first").arg(info->name);
	}
	const QUrl url(config.baseUrl);
	if (!url.isValid() || url.host().isEmpty()
		|| (url.scheme() != QLatin1String("ws") && url.scheme() != QLatin1String("wss"))) {
		return tr("The address has to start with ws:// or wss://");
	}
	return {};
}

void Service::stop() {
	m_running = false;
	removeInterpreter(m_interpreter);
	setState(State::Idle);
}

Interpreter *Service::createInterpreter(const SessionConfig &config, const Interpreter::Options &options) {
	Interpreter *interpreter = new Interpreter(config, options, m_environment.speakerName, this);
	connect(interpreter, &Interpreter::captionChanged, this, &Service::handleCaption);
	connect(interpreter, &Interpreter::audioReceived, this, [this](quint64 captionID, const QByteArray &pcm) {
		m_server->broadcast({ { "type", "audio" },
							  { "caption", QString::number(captionID) },
							  { "pcm", QString::fromLatin1(pcm.toBase64()) } });
	});
	// Own speech might use another model than the one that is selected
	const Pricing pricing = Protocol::pricing(config.provider, config.model);
	connect(interpreter, &Interpreter::audioSent, this, [this, pricing](double seconds) {
		m_sentSeconds += seconds;
		m_cost += seconds * pricing.input / 60;
	});
	connect(interpreter, &Interpreter::audioGenerated, this,
			[this, pricing](double seconds) { m_cost += seconds * pricing.output / 60; });
	connect(interpreter, &Interpreter::utterancesSkipped, this, [this](int count) { m_skipped += count; });
	connect(interpreter, &Interpreter::warning, this, &Service::showWarning);
	return interpreter;
}

void Service::removeInterpreter(Interpreter *&interpreter) {
	if (!interpreter) {
		return;
	}
	const bool isOwn = interpreter != m_interpreter;
	interpreter->disconnect(this);
	// Might be called by a signal of the interpreter
	interpreter->deleteLater();
	interpreter = nullptr;

	// Nothing is going to complete these anymore
	for (Caption &caption : m_captions) {
		if (!caption.final && (caption.session == OWN_SESSION) == isOwn) {
			caption.final = true;
			m_server->broadcast({ { "type", "caption" }, { "caption", toJson(caption) } });
		}
	}
}

void Service::hold() {
	// Has to come first and to last until the button is released, no matter whether the translation works. The user
	// relies on not being heard.
	m_environment.suppressTransmission(true);
	m_isSuppressed = true;

	const bool isNew = m_holdTicks == 0;
	m_holdTicks      = HOLD_TICKS;
	if (isNew) {
		startCapture();
	}
}

void Service::release() {
	m_holdTicks     = 0;
	m_suppressUntil = QDateTime::currentMSecsSinceEpoch() + CAPTURE_TAIL_MS;
	m_captureUntil  = qMin(m_captureUntil, m_suppressUntil);
}

void Service::startCapture() {
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	// Pressed again before the end of the previous utterance was processed
	endCapture(now);

	const SessionConfig config = ownSessionConfig(m_config["speakLanguage"].toString());
	const QString problem      = findProblem(config);
	if (!problem.isEmpty()) {
		showWarning(problem);
		return;
	}

	if (m_ownInterpreter && m_ownInterpreter->config() != config) {
		// Might still be busy with the previous utterance
		m_finishing.append(std::exchange(m_ownInterpreter, nullptr));
	}
	if (!m_ownInterpreter) {
		m_ownInterpreter = createOwnInterpreter(config);
	}

	m_gotMicrophone = false;
	m_captureUntil  = now + MAX_CAPTURE_MS;
	m_environment.captureMicrophone(true);
	m_isCapturing = true;

	m_ownInterpreter->connectToService();
}

Interpreter *Service::createOwnInterpreter(const SessionConfig &config) {
	Interpreter *interpreter = createInterpreter(config, {});
	connect(interpreter, &Interpreter::rejected, this, [this, interpreter](const QString &reason) {
		if (interpreter == m_ownInterpreter) {
			endCapture(QDateTime::currentMSecsSinceEpoch());
			m_ownInterpreter = nullptr;
		}
		m_finishing.removeOne(interpreter);
		// Never had a session and thus doesn't have any captions that would have to be completed
		interpreter->disconnect(this);
		interpreter->deleteLater();
		showWarning(reason);
	});
	return interpreter;
}

void Service::retranslate(quint64 captionID, const QString &source) {
	for (const Caption &caption : m_captions) {
		if (caption.id != captionID || caption.session != OWN_SESSION) {
			continue;
		}
		if (!caption.final) {
			// Might have been corrected in another page
			showWarning(tr("This is still being translated. Please try again afterwards."));
			return;
		}

		const SessionConfig config = ownSessionConfig(caption.language);
		const QString problem      = findProblem(config);
		if (!problem.isEmpty()) {
			showWarning(problem);
			return;
		}
		// Corrections of the same caption have to be processed one after another
		Interpreter *interpreter = nullptr;
		for (Interpreter *candidate : m_finishing + QList< Interpreter * >{ m_ownInterpreter }) {
			if (candidate && candidate->config() == config) {
				interpreter = candidate;
			}
		}
		if (!interpreter) {
			interpreter = createOwnInterpreter(config);
			m_finishing.append(interpreter);
		}
		interpreter->connectToService();
		interpreter->translateText(caption, source, QDateTime::currentMSecsSinceEpoch());
		return;
	}
}

void Service::editTranslation(quint64 captionID, const QString &target) {
	for (Caption &caption : m_captions) {
		if (caption.id == captionID && caption.session == OWN_SESSION && caption.final) {
			caption.target = target;
			caption.edited = true;
		}
	}
}

void Service::endCapture(qint64 now) {
	if (!m_isCapturing) {
		return;
	}
	m_isCapturing = false;
	m_environment.captureMicrophone(false);

	tickCapture(now);
	m_ownInterpreter->endSpeech(OWN_SESSION, now);
	if (!m_gotMicrophone) {
		showWarning(tr("The microphone doesn't provide any audio"));
	}
}

void Service::tickCapture(qint64 now) {
	AudioTap::Block block;
	while (m_microphone.pop(block)) {
		m_gotMicrophone = true;
		m_ownInterpreter->addAudio(block, now);
	}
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

	m_state = m_interpreter->isWorking() ? State::Running : State::Connecting;
}

void Service::broadcastState() {
	m_server->broadcast(state());
	// Whatever follows must not be compared to something that was sent earlier
	m_lastStatus     = {};
	m_lastStatistics = {};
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
			m_interpreter->addAudio(block, now);
		}
		m_interpreter->tick(now);

		if (m_server->hasListeners()) {
			m_lastAttended = now;
		} else if (now - m_lastAttended >= m_environment.unattendedMs) {
			stop();
			setState(State::Idle, tr("Stopped because no page was open"));
		}
	}

	if (m_holdTicks > 0 && --m_holdTicks == 0) {
		// The page is gone
		release();
	}
	if (m_isCapturing) {
		tickCapture(now);
		if (now >= m_captureUntil) {
			endCapture(now);
			if (m_holdTicks > 0) {
				showWarning(tr("Stopped listening after a minute"));
			}
		}
	}
	if (m_isSuppressed && m_holdTicks == 0 && !m_isCapturing && now >= m_suppressUntil) {
		m_environment.suppressTransmission(false);
		m_isSuppressed = false;
	}
	if (m_ownInterpreter) {
		m_ownInterpreter->tick(now);
	}
	for (qsizetype i = m_finishing.size() - 1; i >= 0; --i) {
		m_finishing[i]->tick(now);
		if (!m_finishing[i]->isBusy(now)) {
			m_finishing.takeAt(i)->deleteLater();
		}
	}

	updateState(now);
	broadcastStatus(now);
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
