// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Protocol.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QUrlQuery>

namespace LiveTranslate {

namespace {
	using Type = ServerEvent::Type;

	constexpr int OUTPUT_RATE                = 24000;
	constexpr int CONTINUOUS_IDLE_TIMEOUT_MS = 10 * 1000;

	QByteArray toJson(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

	QByteArray typed(const char *type, QJsonObject object = {}) {
		object.insert(QLatin1String("type"), QLatin1String(type));
		return toJson(object);
	}

	QString base64(const QByteArray &data) { return QString::fromLatin1(data.toBase64()); }

	QUrl withModel(const QString &base, const QString &model) {
		QUrl url(base);
		QUrlQuery query(url);
		query.removeQueryItem(QStringLiteral("model"));
		query.addQueryItem(QStringLiteral("model"), model);
		url.setQuery(query);
		return url;
	}

	/// The Live API of Gemini (BidiGenerateContent)
	class GeminiProtocol : public Protocol {
	public:
		explicit GeminiProtocol(const SessionConfig &config)
			: Protocol(config), m_translateOnly(isTranslateOnly(config.model)) {}

		static bool isTranslateOnly(const QString &model) { return model.contains(QLatin1String("translate")); }

		QUrl url() const override { return QUrl(m_config.baseUrl); }

		Headers headers() const override { return { { "x-goog-api-key", m_config.apiKey.toUtf8() } }; }

		QList< QByteArray > open() const override {
			QJsonObject generation{ { "responseModalities", QJsonArray{ "AUDIO" } } };
			if (!m_config.voice.isEmpty()) {
				generation["speechConfig"] =
					QJsonObject{ { "voiceConfig", QJsonObject{ { "prebuiltVoiceConfig",
																 QJsonObject{ { "voiceName", m_config.voice } } } } } };
			}

			QJsonObject setup{
				{ "model", QString(QLatin1String("models/") + m_config.model) },
				{ "systemInstruction",
				  QJsonObject{ { "parts", QJsonArray{ QJsonObject{ { "text", m_config.instructions } } } } } },
				{ "inputAudioTranscription", QJsonObject() },
				{ "outputAudioTranscription", QJsonObject() },
			};
			if (m_translateOnly) {
				generation["translationConfig"] =
					QJsonObject{ { "targetLanguageCode", languageCode() }, { "echoTargetLanguage", false } };
			} else {
				setup["realtimeInputConfig"] =
					QJsonObject{ { "automaticActivityDetection", QJsonObject{ { "disabled", true } } },
								 { "activityHandling", "NO_INTERRUPTION" } };
			}
			setup["generationConfig"] = generation;
			return { toJson({ { "setup", setup } }) };
		}

		QList< QByteArray > beginSpeech() const override {
			return m_translateOnly ? QList< QByteArray >() : realtimeInput("activityStart", QJsonObject());
		}

		QByteArray audio(const QByteArray &pcm) const override {
			return realtimeInput("audio",
								 QJsonObject{ { "data", base64(pcm) }, { "mimeType", "audio/pcm;rate=16000" } })
				.first();
		}

		QList< QByteArray > endSpeech() const override {
			// Announcing the end of the stream makes the translation models keep the last words back until the next
			// utterance
			return m_translateOnly ? QList< QByteArray >() : realtimeInput("activityEnd", QJsonObject());
		}

		QList< QByteArray > translateText(const QString &text) const override {
			if (m_translateOnly) {
				return {};
			}
			const QJsonObject turn{ { "role", "user" }, { "parts", QJsonArray{ QJsonObject{ { "text", text } } } } };
			return { toJson(
				{ { "clientContent", QJsonObject{ { "turns", QJsonArray{ turn } }, { "turnComplete", true } } } }) };
		}

		QList< ServerEvent > parse(const QByteArray &message) const override {
			const QJsonObject object = QJsonDocument::fromJson(message).object();
			QList< ServerEvent > events;

			if (object.contains(QLatin1String("setupComplete"))) {
				events << ServerEvent{ Type::Ready };
			}
			if (object.contains(QLatin1String("goAway"))) {
				events << ServerEvent{ Type::GoAway };
			}
			if (object.contains(QLatin1String("error"))) {
				events << ServerEvent{ Type::Error, object["error"].toObject()["message"].toString() };
			}

			const QJsonObject content = object["serverContent"].toObject();
			const QString source      = content["inputTranscription"].toObject()["text"].toString();
			if (!source.isEmpty()) {
				events << ServerEvent{ Type::SourceDelta, source };
			}
			const QString target = content["outputTranscription"].toObject()["text"].toString();
			if (!target.isEmpty()) {
				events << ServerEvent{ Type::TargetDelta, target };
			}
			for (const QJsonValue &part : content["modelTurn"].toObject()["parts"].toArray()) {
				const QString data = part.toObject()["inlineData"].toObject()["data"].toString();
				if (!data.isEmpty()) {
					events << ServerEvent{ Type::Audio, {}, {}, QByteArray::fromBase64(data.toLatin1()) };
				}
			}
			if (content["turnComplete"].toBool()) {
				events << ServerEvent{ Type::TurnComplete };
			}
			return events;
		}

		unsigned int inputRate() const override { return 16000; }
		bool hasTurns() const override { return !m_translateOnly; }
		int idleTimeoutMs() const override {
			// The translation models keep sending silence in real time, which is charged like speech
			return m_translateOnly ? CONTINUOUS_IDLE_TIMEOUT_MS : Protocol::idleTimeoutMs();
		}
		bool isStreaming() const override { return m_translateOnly; }

	private:
		QString languageCode() const {
			if (m_config.targetLanguage == QLatin1String("zh-CN")) {
				return QStringLiteral("zh-Hans");
			}
			if (m_config.targetLanguage == QLatin1String("zh-TW")) {
				return QStringLiteral("zh-Hant");
			}
			return m_config.targetLanguage;
		}

		static QList< QByteArray > realtimeInput(const char *field, const QJsonValue &value) {
			return { toJson({ { "realtimeInput", QJsonObject{ { QLatin1String(field), value } } } }) };
		}

		const bool m_translateOnly;
	};

	/// Protocols whose events are derived from those of the OpenAI Realtime API
	class OpenAIStyleProtocol : public Protocol {
	public:
		using Protocol::Protocol;

		QByteArray audio(const QByteArray &pcm) const override {
			return typed("input_audio_buffer.append", { { "audio", base64(pcm) } });
		}

		QList< ServerEvent > parse(const QByteArray &message) const override {
			const QJsonObject object = QJsonDocument::fromJson(message).object();
			const QString type       = object["type"].toString();
			const QString delta      = object["delta"].toString();
			const QString item       = object["item_id"].toString();

			static const QString transcription = QStringLiteral("conversation.item.input_audio_transcription.");
			if (type.startsWith(transcription)) {
				const QStringView kind = QStringView(type).mid(transcription.size());
				if (kind == QLatin1String("delta")) {
					return { { Type::SourceDelta, delta, item } };
				}
				if (kind == QLatin1String("completed") || kind == QLatin1String("updated")) {
					return { { Type::SourceSnapshot, object["transcript"].toString(), item } };
				}
				if (kind == QLatin1String("text")) {
					// "stash" is the part of the text that may still change
					return { { Type::SourceSnapshot, object["text"].toString() + object["stash"].toString(), item } };
				}
				return {};
			}

			if (type == QLatin1String("session.updated")) {
				return { { Type::Ready } };
			}
			if (type == QLatin1String("input_audio_buffer.committed")) {
				return { { Type::Item, {}, item } };
			}
			if (type == QLatin1String("response.output_audio.delta") || type == QLatin1String("response.audio.delta")
				|| type == QLatin1String("session.output_audio.delta")) {
				return { { Type::Audio, {}, {}, QByteArray::fromBase64(delta.toLatin1()) } };
			}
			if (type == QLatin1String("response.output_text.delta") || type == QLatin1String("response.text.delta")
				|| type == QLatin1String("response.output_audio_transcript.delta")
				|| type == QLatin1String("response.audio_transcript.delta")
				|| type == QLatin1String("session.output_transcript.delta")) {
				return { { Type::TargetDelta, delta, {}, {}, type } };
			}
			if (type == QLatin1String("session.input_transcript.delta")) {
				return { { Type::SourceDelta, delta } };
			}
			if (type == QLatin1String("response.text.text")
				|| type == QLatin1String("response.audio_transcript.text")) {
				return {
					{ Type::TargetSnapshot, object["text"].toString() + object["stash"].toString(), {}, {}, type }
				};
			}
			if (type == QLatin1String("response.done")) {
				const QJsonObject response = object["response"].toObject();
				QList< ServerEvent > events;
				if (response["status"].toString() == QLatin1String("failed")) {
					events << ServerEvent{
						Type::Error, response["status_details"].toObject()["error"].toObject()["message"].toString()
					};
				}
				events << ServerEvent{ Type::TurnComplete };
				return events;
			}
			if (type == QLatin1String("error")) {
				const QJsonObject error = object["error"].toObject();
				const QString text      = error["message"].toString();
				return { { Type::Error, text.isEmpty() ? error["code"].toString() : text } };
			}
			return {};
		}
	};

	/// Conversational models that are instructed to translate
	class OpenAIRealtimeProtocol : public OpenAIStyleProtocol {
	public:
		using OpenAIStyleProtocol::OpenAIStyleProtocol;

		QUrl url() const override { return withModel(m_config.baseUrl, m_config.model); }

		QList< QByteArray > open() const override {
			return { typed("session.update", { { "session", m_config.betaFormat ? betaSession() : session() } }) };
		}

		QList< QByteArray > endSpeech() const override {
			return { typed("input_audio_buffer.commit"), typed("response.create") };
		}

		QList< QByteArray > translateText(const QString &text) const override {
			const QJsonArray content{ QJsonObject{ { "type", "input_text" }, { "text", text } } };
			const QJsonObject item{ { "type", "message" }, { "role", "user" }, { "content", content } };
			return { typed("conversation.item.create", { { "item", item } }), typed("response.create") };
		}

	protected:
		virtual QJsonObject session() const {
			const QJsonObject format{ { "type", "audio/pcm" }, { "rate", OUTPUT_RATE } };
			QJsonObject input{ { "format", format },
							   { "turn_detection", QJsonValue::Null },
							   { "transcription", transcription() } };
			QJsonObject output{ { "format", format } };
			if (!m_config.voice.isEmpty()) {
				output["voice"] = m_config.voice;
			}
			QJsonObject session{ { "type", "realtime" },
								 { "instructions", m_config.instructions },
								 { "output_modalities", QJsonArray{ m_config.wantAudio ? "audio" : "text" } },
								 { "audio", QJsonObject{ { "input", input }, { "output", output } } } };
			if (m_config.model.startsWith(QLatin1String("gpt-realtime-2"))) {
				session["reasoning"] = QJsonObject{ { "effort", "minimal" } };
			}
			return session;
		}

		virtual QJsonObject transcription() const {
			if (m_config.provider == QLatin1String("openai")) {
				return { { "model", "gpt-transcribe" }, { "keywords", keyterms() } };
			}
			// Self-hosted servers transcribe with whichever model they have been started with
			return { { "model", m_config.model } };
		}

		QJsonArray keyterms() const {
			// Limits of Grok, which are the strictest ones
			constexpr qsizetype maxTerms      = 100;
			constexpr qsizetype maxTermLength = 50;

			QJsonArray terms;
			for (const auto &phrase : m_config.phrases) {
				if (terms.size() < maxTerms && phrase.first.size() <= maxTermLength) {
					terms << phrase.first;
				}
			}
			return terms;
		}

	private:
		QJsonObject betaSession() const {
			QJsonObject session{ { "instructions", m_config.instructions },
								 { "modalities",
								   m_config.wantAudio ? QJsonArray{ "text", "audio" } : QJsonArray{ "text" } },
								 { "input_audio_format", "pcm16" },
								 { "output_audio_format", "pcm16" },
								 { "input_audio_transcription", QJsonObject{ { "model", "whisper-1" } } },
								 { "turn_detection", QJsonValue::Null } };
			if (!m_config.voice.isEmpty()) {
				session["voice"] = m_config.voice;
			}
			return session;
		}
	};

	class GrokProtocol : public OpenAIRealtimeProtocol {
	public:
		using OpenAIRealtimeProtocol::OpenAIRealtimeProtocol;

	protected:
		QJsonObject session() const override {
			QJsonObject session       = OpenAIRealtimeProtocol::session();
			session["turn_detection"] = QJsonValue::Null;
			session["reasoning"]      = QJsonObject{ { "effort", "none" } };
			if (!m_config.voice.isEmpty()) {
				session["voice"] = m_config.voice;
			}
			return session;
		}

		QJsonObject transcription() const override {
			return { { "model", "grok-transcribe" }, { "keyterms", keyterms() } };
		}
	};

	/// Dedicated translation sessions of OpenAI. They translate continuously and can't be instructed.
	class OpenAITranslateProtocol : public OpenAIStyleProtocol {
	public:
		using OpenAIStyleProtocol::OpenAIStyleProtocol;

		QUrl url() const override {
			QUrl url = withModel(m_config.baseUrl, m_config.model);
			url.setPath(url.path() + QLatin1String("/translations"));
			return url;
		}

		QList< QByteArray > open() const override {
			// Only the language is accepted here, without the region
			const QString language = m_config.targetLanguage.section(QLatin1Char('-'), 0, 0);
			const QJsonObject input{ { "transcription", QJsonObject{ { "model", "gpt-realtime-whisper" } } } };
			const QJsonObject audio{ { "input", input }, { "output", QJsonObject{ { "language", language } } } };
			return { typed("session.update", { { "session", QJsonObject{ { "audio", audio } } } }) };
		}

		QByteArray audio(const QByteArray &pcm) const override {
			return typed("session.input_audio_buffer.append", { { "audio", base64(pcm) } });
		}

		bool hasTurns() const override { return false; }
		int idleTimeoutMs() const override { return CONTINUOUS_IDLE_TIMEOUT_MS; }
		bool isStreaming() const override { return true; }
	};

	/// Qwen-LiveTranslate by Alibaba Cloud
	class QwenTranslateProtocol : public OpenAIStyleProtocol {
	public:
		using OpenAIStyleProtocol::OpenAIStyleProtocol;

		QUrl url() const override { return withModel(m_config.baseUrl, m_config.model); }

		QList< QByteArray > open() const override {
			QJsonObject phrases;
			for (const auto &phrase : m_config.phrases) {
				phrases[phrase.first] = phrase.second;
			}
			const QJsonObject translation{ { "language", m_config.targetLanguage.section(QLatin1Char('-'), 0, 0) },
										   { "corpus", QJsonObject{ { "phrases", phrases } } } };
			const QJsonArray modalities = m_config.wantAudio ? QJsonArray{ "text", "audio" } : QJsonArray{ "text" };
			const QJsonObject detection{ { "type", "server_vad" }, { "silence_duration_ms", SILENCE_MS } };

			// The names of the fields changed with version 3.8 and unknown ones are ignored
			const QJsonObject input{ { "format", QJsonObject{ { "type", "pcm" }, { "sample_rate", 16000 } } },
									 { "turn_detection", detection } };
			QJsonObject audio{ { "input", input } };
			QJsonObject session{ { "translation", translation },  { "output_modalities", modalities },
								 { "modalities", modalities },    { "sample_rate", 16000 },
								 { "input_audio_format", "pcm" }, { "output_audio_format", "pcm" },
								 { "turn_detection", detection } };
			if (!m_config.voice.isEmpty()) {
				audio["output"]  = QJsonObject{ { "voice", m_config.voice } };
				session["voice"] = m_config.voice;
			}
			session["audio"] = audio;
			return { typed("session.update", { { "session", session } }) };
		}

		unsigned int inputRate() const override { return 16000; }
		int trailingSilenceMs() const override { return SILENCE_MS + 300; }
		bool isStreaming() const override { return true; }

	private:
		static constexpr int SILENCE_MS = 500;
	};
} // namespace

const QList< ProviderInfo > &Protocol::providers() {
	static const QList< ProviderInfo > list = {
		{ "gemini",
		  "Google Gemini Live",
		  "wss://generativelanguage.googleapis.com/ws/"
		  "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent",
		  { "gemini-4-live-translate", "gemini-live-1", "gemini-4-live" },
		  "https://aistudio.google.com/apikey",
		  true,
		  "gemini-4-live" },
		{ "openai",
		  "OpenAI Realtime",
		  "wss://api.openai.com/v1/realtime",
		  { "gpt-realtime-translate", "gpt-realtime-2.1" },
		  "https://platform.openai.com/api-keys",
		  true,
		  "gpt-realtime-2.1" },
		{ "grok",
		  "Grok Voice",
		  "wss://api.grok.com/v1/realtime",
		  { "grok-voice-latest", "grok-voice-3.0" },
		  "https://console.x.ai/team/default/api-keys",
		  true },
		{ "qwen",
		  "Qwen LiveTranslate",
		  "wss://dashscope.aliyuncs.com/api-ws/v1/realtime",
		  { "qwen3.8-livetranslate-flash-realtime", "qwen3.5-livetranslate-flash-realtime" },
		  "https://bailian.console.aliyun.com",
		  true },
		{ "custom",
		  "OpenAI Realtime compatible",
		  "ws://127.0.0.1:8000/v1/realtime",
		  { "Qwen/Qwen3-Omni-30B-A3B-Instruct" },
		  {},
		  false },
	};
	return list;
}

const ProviderInfo *Protocol::provider(const QString &id) {
	for (const ProviderInfo &info : providers()) {
		if (info.id == id) {
			return &info;
		}
	}
	return nullptr;
}

Capabilities Protocol::capabilities(const QString &provider, const QString &model) {
	const bool translateOnly = model.contains(QLatin1String("translate"));
	if (provider == QLatin1String("gemini")) {
		return { !translateOnly, true, false, true };
	}
	if (provider == QLatin1String("openai") && translateOnly) {
		return { false, false, false, false, false };
	}
	if (provider == QLatin1String("qwen")) {
		return { false, true, true, true, false };
	}
	return { true, true, true, true };
}

QString Protocol::ownSpeechModel(const QString &provider, const QString &model) {
	const QString &conversationModel = Protocol::provider(provider)->conversationModel;
	return capabilities(provider, model).bidirectional || conversationModel.isEmpty() ? model : conversationModel;
}

Pricing Protocol::pricing(const QString &provider, const QString &model) {
	const bool translateOnly = model.contains(QLatin1String("translate"));
	if (provider == QLatin1String("gemini")) {
		return translateOnly ? Pricing{ 0.0053, 0.0315 } : Pricing{ 0.005, 0.018 };
	}
	if (provider == QLatin1String("openai") && translateOnly) {
		return { 0.034, 0 };
	}
	if (provider == QLatin1String("openai")) {
		return { 0.019, 0.077 };
	}
	if (provider == QLatin1String("grok")) {
		return { 0.08, 0.08 };
	}
	return {};
}

QUrl Protocol::modelsUrl(const SessionConfig &config) {
	QUrl url(config.baseUrl);
	url.setScheme(url.scheme() == QLatin1String("ws") ? QStringLiteral("http") : QStringLiteral("https"));
	url.setQuery(QString());

	if (config.provider == QLatin1String("gemini")) {
		url.setPath(QStringLiteral("/v1beta/models"));
		url.setQuery(QStringLiteral("pageSize=1000"));
	} else if (config.provider == QLatin1String("qwen")) {
		url.setPath(QStringLiteral("/compatible-mode/v1/models"));
	} else {
		// .../v1/realtime -> .../v1/models
		url.setPath(url.path().section(QLatin1Char('/'), 0, -2) + QLatin1String("/models"));
	}
	return url;
}

QStringList Protocol::parseModels(const QString &provider, const QByteArray &list) {
	const QJsonObject object = QJsonDocument::fromJson(list).object();
	QStringList models;

	if (provider == QLatin1String("gemini")) {
		for (const QJsonValue &value : object["models"].toArray()) {
			const QString name = value["name"].toString().section(QLatin1Char('/'), -1);
			// Those for transcribing use the same interface, but don't translate
			if (value["supportedGenerationMethods"].toArray().contains(QStringLiteral("bidiGenerateContent"))
				&& !name.contains(QLatin1String("transcribe"))) {
				models << name;
			}
		}
	} else {
		for (const QJsonValue &value : object["data"].toArray()) {
			const QString name    = value["id"].toString();
			const auto isNamed    = [&name](const char *part) { return name.contains(QLatin1String(part)); };
			const bool isRealtime = isNamed("realtime");

			bool isSuitable = !name.isEmpty();
			if (provider == QLatin1String("openai")) {
				isSuitable = isRealtime && !isNamed("whisper") && !isNamed("transcribe");
			} else if (provider == QLatin1String("grok")) {
				isSuitable = isNamed("voice");
			} else if (provider == QLatin1String("qwen")) {
				isSuitable = isRealtime && isNamed("livetranslate");
			}
			if (isSuitable) {
				models << name;
			}
		}
	}

	models.removeDuplicates();
	models.sort();
	return models;
}

std::unique_ptr< Protocol > Protocol::create(const SessionConfig &config) {
	if (config.provider == QLatin1String("gemini")) {
		return std::make_unique< GeminiProtocol >(config);
	}
	if (config.provider == QLatin1String("openai") && config.model.contains(QLatin1String("translate"))) {
		return std::make_unique< OpenAITranslateProtocol >(config);
	}
	if (config.provider == QLatin1String("openai") || config.provider == QLatin1String("custom")) {
		return std::make_unique< OpenAIRealtimeProtocol >(config);
	}
	if (config.provider == QLatin1String("grok")) {
		return std::make_unique< GrokProtocol >(config);
	}
	if (config.provider == QLatin1String("qwen")) {
		return std::make_unique< QwenTranslateProtocol >(config);
	}
	return nullptr;
}

Headers Protocol::headers() const {
	if (m_config.apiKey.isEmpty()) {
		return {};
	}
	return { { "Authorization", "Bearer " + m_config.apiKey.toUtf8() } };
}

} // namespace LiveTranslate
