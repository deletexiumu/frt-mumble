// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "livetranslate/AudioTap.h"
#include "livetranslate/Prompt.h"
#include "livetranslate/Protocol.h"
#include "livetranslate/Service.h"
#include "livetranslate/SpeechStream.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

using namespace LiveTranslate;
using Type = ServerEvent::Type;

namespace {
QJsonObject json(const QByteArray &data) {
	return QJsonDocument::fromJson(data).object();
}

/// Whether this is the silence that Gemini receives after an utterance
bool isSilence(const QJsonObject &message) {
	const QString data = message["realtimeInput"].toObject()["audio"].toObject()["data"].toString();
	return !data.isEmpty() && QByteArray::fromBase64(data.toLatin1()).count('\0') > 1000
		   && QByteArray::fromBase64(data.toLatin1()).count('\0') == QByteArray::fromBase64(data.toLatin1()).size();
}

/// A translation service that runs in this process
class MockService : public QObject {
public:
	struct Client {
		QTcpSocket *socket;
		QByteArray request;
		QByteArray buffer;
		QList< QJsonObject > messages;
		bool upgraded = false;
	};
	using Handler = std::function< void(Client &client, const QJsonObject &message) >;

	explicit MockService(Handler handler, QByteArray refusal = {})
		: m_handler(std::move(handler)), m_refusal(std::move(refusal)) {
		m_server.listen(QHostAddress::LocalHost);
		connect(&m_server, &QTcpServer::newConnection, this, [this]() {
			auto client    = std::make_shared< Client >();
			client->socket = m_server.nextPendingConnection();
			clients.push_back(client);
			connect(client->socket, &QTcpSocket::readyRead, this, [this, client]() {
				client->buffer += client->socket->readAll();
				read(*client);
			});
		});
	}

	QString url() const { return QStringLiteral("ws://127.0.0.1:%1/v1/realtime").arg(m_server.serverPort()); }

	/// Splits the message into two frames in order to test fragmentation
	static void send(Client &client, const QJsonObject &message) {
		const QByteArray data = QJsonDocument(message).toJson(QJsonDocument::Compact);
		client.socket->write(frame(0x01, data.left(5)) + frame(0x89, "ping") + frame(0x80, data.mid(5)));
	}
	static void send(Client &client, const char *type, QJsonObject message = {}) {
		message["type"] = QLatin1String(type);
		send(client, message);
	}
	static void close(Client &client, quint16 code, const QByteArray &reason) {
		QByteArray payload(2, '\0');
		qToBigEndian(code, payload.data());
		client.socket->write(frame(0x88, payload + reason));
	}

	std::vector< std::shared_ptr< Client > > clients;

private:
	static QByteArray frame(int first, const QByteArray &payload) {
		QByteArray data;
		data += static_cast< char >(first);
		if (payload.size() < 126) {
			data += static_cast< char >(payload.size());
		} else {
			data += static_cast< char >(126);
			data.resize(4);
			qToBigEndian(static_cast< quint16 >(payload.size()), data.data() + 2);
		}
		return data + payload;
	}

	void read(Client &client) {
		if (!client.upgraded) {
			const qsizetype end = client.buffer.indexOf("\r\n\r\n");
			if (end < 0) {
				return;
			}
			client.request = client.buffer.left(end);
			client.buffer.remove(0, end + 4);
			if (!m_refusal.isEmpty()) {
				client.socket->write(m_refusal);
				return;
			}
			client.upgraded          = true;
			const qsizetype keyBegin = client.request.indexOf("Sec-WebSocket-Key: ") + 19;
			const QByteArray key     = client.request.mid(keyBegin, 24) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
			client.socket->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
								 "Sec-WebSocket-Accept: "
								 + QCryptographicHash::hash(key, QCryptographicHash::Sha1).toBase64() + "\r\n\r\n");
			if (connected) {
				connected(client);
			}
		}

		while (client.buffer.size() >= 6) {
			const int opcode     = client.buffer[0] & 0x0F;
			qsizetype headerSize = 2;
			quint64 length       = static_cast< quint8 >(client.buffer[1]) & 0x7F;
			// Clients have to mask their frames
			QVERIFY(client.buffer[1] & 0x80);
			if (length == 126) {
				length     = qFromBigEndian< quint16 >(client.buffer.constData() + 2);
				headerSize = 4;
			} else if (length == 127) {
				length     = qFromBigEndian< quint64 >(client.buffer.constData() + 2);
				headerSize = 10;
			}
			if (static_cast< quint64 >(client.buffer.size()) < static_cast< quint64 >(headerSize) + 4 + length) {
				return;
			}
			const QByteArray mask = client.buffer.mid(headerSize, 4);
			QByteArray payload    = client.buffer.mid(headerSize + 4, static_cast< qsizetype >(length));
			client.buffer.remove(0, headerSize + 4 + static_cast< qsizetype >(length));
			for (qsizetype i = 0; i < payload.size(); ++i) {
				payload[i] = static_cast< char >(payload[i] ^ mask[i % 4]);
			}

			if (opcode == 0xA) {
				QCOMPARE(payload, QByteArray("ping"));
			} else if (opcode == 0x1) {
				client.messages << json(payload);
				m_handler(client, client.messages.last());
			}
		}
	}

	QTcpServer m_server;
	const Handler m_handler;
	const QByteArray m_refusal;

public:
	std::function< void(Client &client) > connected;
};

/// The part of the client that surrounds the service
struct Fixture {
	explicit Fixture(int unattendedMs = 60000, const QByteArray &config = "{}")
		: isConfigured(write(config)),
		  service(QDir(directory.path()),
				  { [](quint32 session) { return QStringLiteral("User %1").arg(session); }, []() { return true; },
					[]() { return false; }, [this](bool enable) { isMicrophoneOpen = enable; },
					[this](bool enable) {
						isSuppressed = enable;
						releases += !enable;
					},
					unattendedMs }),
		  url(service.open()) {}

	bool write(const QByteArray &config) {
		QFile file(directory.filePath("live_translate.json"));
		return file.open(QIODevice::WriteOnly) && file.write(config) == config.size();
	}

	/// Opens the stream of events like a page does
	void listen(QTcpSocket &socket) {
		socket.connectToHost(url.host(), static_cast< quint16 >(url.port()));
		socket.write("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(url.port())
					 + "\r\nX-Mumble-Token: " + url.fragment().toLatin1() + "\r\n\r\n");
		QTRY_VERIFY(socket.bytesAvailable() > 0);
	}

	/// @returns The status and the body
	std::pair< int, QJsonObject > request(const QByteArray &method, const QByteArray &path,
										  const QJsonObject &body = {}, const QByteArray &extraHeaders = {},
										  bool withToken = true) {
		QTcpSocket socket;
		socket.connectToHost(url.host(), static_cast< quint16 >(url.port()));
		const QByteArray data = QJsonDocument(body).toJson(QJsonDocument::Compact);
		QByteArray headers    = extraHeaders;
		if (!headers.contains("Host:")) {
			headers += "Host: 127.0.0.1:" + QByteArray::number(url.port()) + "\r\n";
		}
		if (withToken) {
			headers += "X-Mumble-Token: " + url.fragment().toLatin1() + "\r\n";
		}
		socket.write(method + " " + path + " HTTP/1.1\r\n" + headers
					 + "Content-Length: " + QByteArray::number(data.size()) + "\r\n\r\n" + data);
		if (!QTest::qWaitFor([&]() { return socket.state() == QAbstractSocket::UnconnectedState; })) {
			return { 0, {} };
		}
		const QByteArray response = socket.readAll();
		return { response.split(' ').value(1).toInt(), json(response.mid(response.indexOf("\r\n\r\n") + 4)) };
	}

	QJsonObject state() { return request("GET", "/api/state").second; }
	QString statusName() { return state()["status"].toObject()["state"].toString(); }

	void configure(const QString &provider, const QString &model, const QString &baseUrl, QJsonObject more = {}) {
		more["provider"] = provider;
		more["settings"] = QJsonObject{ { "model", model }, { "baseUrl", baseUrl }, { "apiKey", "secret-key" } };
		QCOMPARE(request("POST", "/api/config", more).first, 200);
	}

	/// Provides audio in the way AudioInput does
	void speakIntoMicrophone(int milliseconds) {
		const std::vector< short > pcm(480, 1000);
		for (int time = 0; time < milliseconds; time += 10) {
			service.addMicrophone(48000, pcm.data(), 480);
		}
	}

	/// Transmits in the way AudioOutput does, just faster
	void speak(quint32 session, int milliseconds, float amplitude = 0.3f) {
		std::vector< float > pcm(480);
		for (int time = 0; time < milliseconds; time += 10) {
			for (std::size_t i = 0; i < pcm.size(); ++i) {
				pcm[i] = amplitude * std::sin(static_cast< float >(i) * 0.05f);
			}
			service.addAudio(session, 48000, pcm.data(), 480, 1);
		}
	}

	QTemporaryDir directory;
	bool isConfigured;
	bool isMicrophoneOpen = false;
	bool isSuppressed     = false;
	int releases          = 0;
	Service service;
	QUrl url;
};

SessionConfig config(const QString &provider, const QString &model) {
	SessionConfig config;
	config.provider       = provider;
	config.model          = model;
	config.baseUrl        = Protocol::provider(provider)->baseUrl;
	config.apiKey         = "key";
	config.targetLanguage = "zh-CN";
	config.instructions   = "Translate";
	config.phrases        = { { "basi", "皇冠蜥级" } };
	return config;
}
} // namespace

class TestLiveTranslate : public QObject {
	Q_OBJECT

private slots:
	void audioTap() {
		AudioTap tap;
		AudioTap::Block block;
		QVERIFY(!tap.pop(block));

		const std::vector< float > stereo = { 0.2f, 0.4f, -1.0f, 0.0f };
		// More than fits at once, in order to cover the wrap-around
		for (int i = 0; i < 3000; ++i) {
			tap.push(7, 44100, stereo.data(), 2, 2);
			QVERIFY(tap.pop(block));
			QCOMPARE(block.session, 7u);
			QCOMPARE(block.sampleRate, 44100u);
			QCOMPARE(block.samples.size(), std::size_t(2));
			QCOMPARE(block.samples[0], 0.3f);
			QCOMPARE(block.samples[1], -0.5f);
		}

		// Overflow drops the new audio, but keeps the old one intact
		const std::vector< float > large(100000, 0.5f);
		for (int i = 0; i < 10; ++i) {
			tap.push(1, 48000, large.data(), 100000, 1);
		}
		int count = 0;
		while (tap.pop(block)) {
			QCOMPARE(block.samples, large);
			++count;
		}
		QCOMPARE(count, 5);
	}

	void speechStream() {
		const std::vector< float > loud(480, 0.2f);
		const std::vector< float > silent(480, 0.0f);
		SpeechStream stream(16000, 0.004f, 0);

		const auto feed = [&](const std::vector< float > &samples, int milliseconds) {
			SpeechStream::Result sum;
			for (int time = 0; time < milliseconds; time += 10) {
				const SpeechStream::Result result = stream.push(samples, 48000, 0);
				sum.started |= result.started;
				sum.ended |= result.ended;
				sum.pcm += result.pcm;
			}
			return sum;
		};

		QVERIFY(!feed(silent, 1000).started);
		// A click
		QVERIFY(!feed(loud, 20).started);
		QVERIFY(!feed(silent, 100).started);

		const SpeechStream::Result speech = feed(loud, 500);
		QVERIFY(speech.started);
		QVERIFY(!speech.ended);
		// 16 samples per millisecond with 2 bytes each. The lead-in precedes the speech.
		QVERIFY(speech.pcm.size() > 600 * 32 && speech.pcm.size() <= 800 * 32);
		QVERIFY(!feed(silent, 500).ended);
		QVERIFY(feed(silent, 300).ended);

		// The speaker stops transmitting without any silence
		QVERIFY(feed(loud, 500).started);
		QVERIFY(!stream.poll(100).ended);
		QVERIFY(stream.poll(400).ended);
		QVERIFY(!stream.isSpeaking());

		// Endless speech is cut
		SpeechStream limited(16000, 0.004f, 1000);
		int utterances = 0;
		for (int time = 0; time < 5000; time += 10) {
			utterances += limited.push(loud, 48000, 0).ended;
		}
		QCOMPARE(utterances, 4);
	}

	void prompt() {
		PromptOptions options;
		options.myLanguage    = "zh-CN";
		options.otherLanguage = "en";
		options.customTerms   = "CFNI=暴风舰队型\n4-HWWF";
		options.eveTerms      = true;

		QString text = buildPrompt(options);
		QVERIFY(text.contains("Translate everything into Simplified Chinese"));
		QVERIFY(text.contains("- CFNI = 暴风舰队型"));
		QVERIFY(text.contains("- 4-HWWF = 4-HWWF"));
		QVERIFY(text.contains("- basi = 皇冠蜥级"));
		QVERIFY(!text.contains('%'));

		options.direction = Direction::ToOther;
		QCOMPARE(targetLanguage(options), QStringLiteral("en"));
		QVERIFY(buildPrompt(options).contains("- 皇冠蜥级 = basi"));
		QVERIFY(buildPrompt(options).contains("- 暴风舰队型 = CFNI"));
		QVERIFY(buildPrompt(options).contains("- 轻拦 = dictor"));
		QVERIFY(buildPrompt(options).contains("- 重拦 = hic"));
		QVERIFY(buildPrompt(options).contains("- 轻重拦 = DICs and HICs"));
		QVERIFY(buildPrompt(options).contains("- 后勤 = logi"));

		options.direction     = Direction::Both;
		options.eveTerms      = false;
		options.otherLanguage = "ja";
		text                  = buildPrompt(options);
		QVERIFY(text.contains("Translate Simplified Chinese into Japanese"));
		QVERIFY(!text.contains("EVE"));
	}

	void geminiTranslate() {
		const auto protocol = Protocol::create(config("gemini", "gemini-4-live-translate"));
		QCOMPARE(protocol->headers().first().first, QByteArray("x-goog-api-key"));
		// The key must not end up in logs of proxies
		QVERIFY(!protocol->url().toString().contains("key"));

		const QJsonObject setup = json(protocol->open().first())["setup"].toObject();
		QCOMPARE(setup["model"].toString(), QStringLiteral("models/gemini-4-live-translate"));
		QVERIFY(!setup.contains("realtimeInputConfig"));
		QCOMPARE(setup["generationConfig"].toObject()["translationConfig"].toObject()["targetLanguageCode"].toString(),
				 QStringLiteral("zh-Hans"));
		QVERIFY(protocol->beginSpeech().isEmpty());
		QVERIFY(protocol->endSpeech().isEmpty());
		QVERIFY(protocol->translateText("x").isEmpty());
		QVERIFY(!protocol->hasTurns());

		const auto events = protocol->parse(
			R"({"serverContent":{"inputTranscription":{"text":"Hi"},"outputTranscription":{"text":"你好"},)"
			R"("modelTurn":{"parts":[{"inlineData":{"data":"AAE=","mimeType":"audio/pcm;rate=24000"}}]}}})");
		QCOMPARE(events.size(), 3);
		QVERIFY(events[0].type == Type::SourceDelta && events[0].text == "Hi");
		QVERIFY(events[1].type == Type::TargetDelta && events[1].text == "你好");
		QVERIFY(events[2].type == Type::Audio && events[2].audio == QByteArray("\0\1", 2));
		QVERIFY(protocol->parse(R"({"setupComplete":{}})").first().type == Type::Ready);
		QVERIFY(protocol->parse(R"({"goAway":{"timeLeft":"5s"}})").first().type == Type::GoAway);
	}

	void geminiConversation() {
		const auto protocol     = Protocol::create(config("gemini", "gemini-live-1"));
		const QJsonObject setup = json(protocol->open().first())["setup"].toObject();
		QVERIFY(!setup["generationConfig"].toObject().contains("translationConfig"));
		QVERIFY(setup["realtimeInputConfig"].toObject()["automaticActivityDetection"].toObject()["disabled"].toBool());
		QVERIFY(json(protocol->beginSpeech().first())["realtimeInput"].toObject().contains("activityStart"));
		QVERIFY(json(protocol->endSpeech().first())["realtimeInput"].toObject().contains("activityEnd"));
		QVERIFY(json(protocol->translateText("x").first())["clientContent"].toObject()["turnComplete"].toBool());
		QVERIFY(protocol->parse(R"({"serverContent":{"turnComplete":true}})").first().type == Type::TurnComplete);
	}

	void openAITranslate() {
		const auto protocol = Protocol::create(config("openai", "gpt-realtime-translate"));
		QCOMPARE(protocol->url(), QUrl("wss://api.openai.com/v1/realtime/translations?model=gpt-realtime-translate"));
		QCOMPARE(protocol->headers().first().second, QByteArray("Bearer key"));
		const QJsonObject audio = json(protocol->open().first())["session"].toObject()["audio"].toObject();
		QCOMPARE(audio["output"].toObject()["language"].toString(), QStringLiteral("zh"));
		QCOMPARE(json(protocol->audio("ab"))["type"].toString(), QStringLiteral("session.input_audio_buffer.append"));
		QVERIFY(protocol->parse(R"({"type":"session.output_transcript.delta","delta":"你"})").first().type
				== Type::TargetDelta);
		QVERIFY(protocol->parse(R"({"type":"session.input_transcript.delta","delta":"y"})").first().type
				== Type::SourceDelta);
	}

	void openAIConversation() {
		const auto protocol       = Protocol::create(config("openai", "gpt-realtime-2.1"));
		const QJsonObject session = json(protocol->open().first())["session"].toObject();
		QCOMPARE(session["type"].toString(), QStringLiteral("realtime"));
		QCOMPARE(session["output_modalities"].toArray(), QJsonArray{ "text" });
		QVERIFY(session["audio"].toObject()["input"].toObject()["turn_detection"].isNull());
		QCOMPARE(protocol->endSpeech().size(), 2);
		QCOMPARE(json(protocol->endSpeech()[0])["type"].toString(), QStringLiteral("input_audio_buffer.commit"));
		QCOMPARE(json(protocol->endSpeech()[1])["type"].toString(), QStringLiteral("response.create"));

		const auto failure = protocol->parse(
			R"({"type":"response.done","response":{"status":"failed","status_details":{"error":{"message":"No"}}}})");
		QCOMPARE(failure.size(), 2);
		QVERIFY(failure[0].type == Type::Error && failure[0].text == "No");
		QVERIFY(failure[1].type == Type::TurnComplete);
	}

	void grok() {
		const auto protocol       = Protocol::create(config("grok", "grok-voice-latest"));
		const QJsonObject session = json(protocol->open().first())["session"].toObject();
		const QJsonObject input   = session["audio"].toObject()["input"].toObject();
		QCOMPARE(input["transcription"].toObject()["model"].toString(), QStringLiteral("grok-transcribe"));
		QCOMPARE(input["transcription"].toObject()["keyterms"].toArray(), QJsonArray{ "basi" });
		// Grok sends the entire transcript each time
		QVERIFY(protocol->parse(R"({"type":"conversation.item.input_audio_transcription.updated","transcript":"a b"})")
					.first()
					.type
				== Type::SourceSnapshot);
	}

	void qwen() {
		const auto protocol       = Protocol::create(config("qwen", "qwen3.5-livetranslate-flash-realtime"));
		const QJsonObject session = json(protocol->open().first())["session"].toObject();
		QCOMPARE(session["translation"].toObject()["language"].toString(), QStringLiteral("zh"));
		QCOMPARE(session["translation"].toObject()["corpus"].toObject()["phrases"].toObject()["basi"].toString(),
				 QStringLiteral("皇冠蜥级"));
		const auto events = protocol->parse(R"({"type":"response.text.text","text":"你","stash":"好"})");
		QVERIFY(events.first().type == Type::TargetSnapshot && events.first().text == "你好");
	}

	void models() {
		const auto address = [](const QString &provider) {
			return Protocol::modelsUrl(config(provider, "x")).toString();
		};
		QCOMPARE(address("gemini"),
				 QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000"));
		QCOMPARE(address("openai"), QStringLiteral("https://api.openai.com/v1/models"));
		QCOMPARE(address("grok"), QStringLiteral("https://api.grok.com/v1/models"));
		QCOMPARE(address("qwen"), QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1/models"));
		QCOMPARE(address("custom"), QStringLiteral("http://127.0.0.1:8000/v1/models"));

		QCOMPARE(Protocol::parseModels(
					 "gemini",
					 R"({"models":[{"name":"models/b-live","supportedGenerationMethods":["bidiGenerateContent"]},)"
					 R"({"name":"models/pro","supportedGenerationMethods":["generateContent","countTokens"]},)"
					 R"({"name":"models/transcribe-live","supportedGenerationMethods":["bidiGenerateContent"]},)"
					 R"({"name":"models/a-live-translate","supportedGenerationMethods":["bidiGenerateContent"]}]})"),
				 (QStringList{ "a-live-translate", "b-live" }));
		QCOMPARE(Protocol::parseModels("openai", R"({"data":[{"id":"gpt-5"},{"id":"gpt-realtime-2.1"},)"
												 R"({"id":"gpt-realtime-whisper"},{"id":"gpt-realtime-translate"}]})"),
				 (QStringList{ "gpt-realtime-2.1", "gpt-realtime-translate" }));
		QCOMPARE(Protocol::parseModels("custom", R"({"data":[{"id":"anything"}]})"), QStringList{ "anything" });
		QVERIFY(Protocol::parseModels("openai", "<html>").isEmpty());
	}

	void fetchingModels() {
		// The refusal is an ordinary HTTP response here
		MockService mock([](MockService::Client &, const QJsonObject &) {},
						 "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 28\r\n\r\n"
						 R"({"data":[{"id":"my-model"}]})"
						 "\n");
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		QVERIFY(fixture.state()["models"].toArray().isEmpty());
		fixture.request("POST", "/api/models");
		QTRY_COMPARE(fixture.state()["models"].toArray(), QJsonArray{ "my-model" });
		QVERIFY(mock.clients[0]->request.startsWith("GET /v1/models HTTP/1.1"));
		QVERIFY(mock.clients[0]->request.toLower().contains("authorization: bearer secret-key"));

		// Another server of the same kind that doesn't have a list
		MockService other([](MockService::Client &, const QJsonObject &) {},
						  "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
		fixture.configure("custom", "model", other.url());
		fixture.request("POST", "/api/models");
		QTRY_COMPARE(other.clients.size(), std::size_t(1));
		QTest::qWait(200);
		QVERIFY(fixture.state()["models"].toArray().isEmpty());

		// Other settings don't matter
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/models");
		QTRY_VERIFY(!fixture.state()["models"].toArray().isEmpty());
		fixture.request("POST", "/api/config", { { "lanes", 3 } });
		QVERIFY(!fixture.state()["models"].toArray().isEmpty());

		// The answer arrives after the change
		fixture.request("POST", "/api/models");
		fixture.configure("openai", "gpt-realtime-2.1", {});
		QTest::qWait(200);
		QVERIFY(fixture.state()["models"].toArray().isEmpty());
	}

	void webServerAccess() {
		Fixture fixture;
		QCOMPARE(fixture.request("GET", "/", {}, {}, false).first, 200);
		QCOMPARE(fixture.request("GET", "/app.js", {}, {}, false).first, 200);
		QCOMPARE(fixture.request("GET", "/../secret", {}, {}, false).first, 404);

		QCOMPARE(fixture.request("GET", "/api/state").first, 200);
		QCOMPARE(fixture.request("GET", "/api/state", {}, {}, false).first, 401);
		QCOMPARE(fixture.request("GET", "/api/state", {}, "X-Mumble-Token: wrong\r\n", false).first, 401);
		// A web site whose domain points to this computer
		QCOMPARE(fixture.request("GET", "/api/state", {}, "Host: example.com\r\n").first, 403);
		QCOMPARE(fixture.request("POST", "/api/stop", {}, "Origin: https://example.com\r\n").first, 403);
	}

	void configuration() {
		Fixture fixture;
		fixture.configure("openai", "gpt-realtime-2.1", {}, { { "lanes", 3 }, { "direction", 5 } });

		const QByteArray state = QJsonDocument(fixture.state()).toJson();
		QVERIFY(!state.contains("secret-key"));
		QVERIFY(!state.contains(fixture.url.fragment().toLatin1()));
		const QJsonObject config = fixture.state()["config"].toObject();
		QVERIFY(config["providers"].toObject()["openai"].toObject()["hasKey"].toBool());
		QCOMPARE(config["lanes"].toInt(), 3);
		// Values of the wrong type are ignored
		QCOMPARE(config["direction"].toString(), QStringLiteral("toMine"));

		QFile file(fixture.directory.filePath("live_translate.json"));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QVERIFY(file.readAll().contains("secret-key"));
#ifndef Q_OS_WIN
		QVERIFY(!(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
	}

	void missingKey() {
		Fixture fixture;
		fixture.request("POST", "/api/start");
		QCOMPARE(fixture.statusName(), QStringLiteral("error"));
	}

	void conversation() {
		// Translates each utterance after it was committed. The transcript follows after the translation.
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				MockService::send(client, "session.updated");
			} else if (type == "input_audio_buffer.commit") {
				const QString item = QString::number(client.messages.size());
				MockService::send(client, "input_audio_buffer.committed", { { "item_id", item } });
			} else if (type == "response.create") {
				const QString item = QString::number(client.messages.size() - 1);
				MockService::send(client, "response.output_text.delta", { { "delta", "译" } });
				MockService::send(client, "response.output_text.delta", { { "delta", QString("文" + item) } });
				MockService::send(client, "response.done");
				MockService::send(client, "conversation.item.input_audio_transcription.completed",
								  { { "item_id", item }, { "transcript", QString("text" + item) } });
			}
		});

		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("running"));
		QVERIFY(mock.clients[0]->request.contains("GET /v1/realtime?model=model HTTP/1.1"));
		QVERIFY(mock.clients[0]->request.contains("Authorization: Bearer secret-key"));

		// Both talk at the same time
		fixture.speak(1, 400);
		fixture.speak(2, 400);
		QTRY_COMPARE(mock.clients.size(), std::size_t(2));
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 2);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["source"].toString().startsWith("text"));
		QTRY_VERIFY(fixture.state()["captions"].toArray()[1].toObject()["source"].toString().startsWith("text"));

		// The next utterance reuses a connection
		fixture.speak(1, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 3);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[2].toObject()["source"].toString().startsWith("text"));
		QCOMPARE(mock.clients.size(), std::size_t(2));

		QStringList speakers;
		for (const QJsonValue &value : fixture.state()["captions"].toArray()) {
			const QJsonObject caption = value.toObject();
			speakers << caption["speaker"].toString();
			QVERIFY(caption["final"].toBool());
			// Translation and transcript belong together
			QCOMPARE(caption["target"].toString().mid(2), caption["source"].toString().mid(4));
		}
		QCOMPARE(speakers, (QStringList{ "User 1", "User 2", "User 1" }));

		fixture.request("POST", "/api/stop");
		QCOMPARE(fixture.statusName(), QStringLiteral("idle"));
	}

	void waitingForLane() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				MockService::send(client, "session.updated");
			} else if (type == "response.create") {
				MockService::send(client, "response.output_text.delta", { { "delta", "x" } });
				MockService::send(client, "response.done");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url(), { { "lanes", 1 } });
		fixture.request("POST", "/api/start");

		// Even before the connection is established
		fixture.speak(1, 300);
		fixture.speak(2, 300);
		fixture.speak(3, 300);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 3);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[2].toObject()["final"].toBool());
		QCOMPARE(mock.clients.size(), std::size_t(1));
	}

	void continuousTranslation() {
		// Starts to translate during the utterance and never reports its end
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message.contains("setup")) {
				MockService::send(client, QJsonObject{ { "setupComplete", QJsonObject() } });
			} else if (isSilence(message) && !client.socket->property("isDone").toBool()) {
				client.socket->setProperty("isDone", true);
				MockService::send(client,
								  { { "serverContent",
									  QJsonObject{ { "inputTranscription", QJsonObject{ { "text", "Hello" } } },
												   { "outputTranscription", QJsonObject{ { "text", "你好" } } } } } });
			}
		});
		Fixture fixture;
		fixture.configure("gemini", "gemini-4-live-translate", mock.url());
		fixture.request("POST", "/api/start");
		fixture.speak(1, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());
		QCOMPARE(fixture.state()["captions"].toArray()[0].toObject()["target"].toString(), QStringLiteral("你好"));
	}

	void continuousSilence() {
		// After the translation, Gemini continues to send silence in real time until the connection is closed
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message.contains("setup")) {
				MockService::send(client, QJsonObject{ { "setupComplete", QJsonObject() } });
				return;
			}
			if (!isSilence(message) || client.socket->findChild< QTimer * >()) {
				return;
			}
			const auto audio = [](const QByteArray &pcm) {
				const QJsonObject part{ { "inlineData",
										  QJsonObject{ { "data", QString::fromLatin1(pcm.toBase64()) } } } };
				return QJsonObject{
					{ "serverContent", QJsonObject{ { "modelTurn", QJsonObject{ { "parts", QJsonArray{ part } } } } } }
				};
			};
			MockService::send(
				client,
				{ { "serverContent", QJsonObject{ { "outputTranscription", QJsonObject{ { "text", "Hello" } } } } } });
			// 100 ms of audio per 100 ms: two seconds of speech, then silence
			QTimer *timer      = new QTimer(client.socket);
			QTcpSocket *socket = client.socket;
			connect(timer, &QTimer::timeout, socket, [timer, socket, audio]() {
				const int count = timer->property("count").toInt();
				timer->setProperty("count", count + 1);
				MockService::Client target;
				target.socket = socket;
				MockService::send(target, audio(QByteArray(4800, count < 20 ? 0x11 : 0)));
			});
			timer->start(100);
		});
		Fixture fixture;
		QTcpSocket page;
		fixture.configure("gemini", "gemini-4-live-translate", mock.url(), { { "lanes", 1 }, { "wantAudio", true } });
		fixture.listen(page);
		fixture.request("POST", "/api/start");
		fixture.speak(1, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTest::qWait(1800);
		// The text is complete, but the speech is not
		QVERIFY(!fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());

		// The speech and half a second of silence
		const qsizetype chunks = page.readAll().count(R"("type":"audio")");
		QVERIFY2(chunks >= 24 && chunks <= 26, qPrintable(QString::number(chunks)));

		// Silence costs money, too
		QTRY_VERIFY_WITH_TIMEOUT(mock.clients[0]->socket->state() == QAbstractSocket::UnconnectedState, 12000);
		const double cost = fixture.state()["statistics"].toObject()["cost"].toDouble();
		QTest::qWait(500);
		QCOMPARE(fixture.state()["statistics"].toObject()["cost"].toDouble(), cost);

		// The next one leads to a new connection
		fixture.speak(2, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 2);
		QCOMPARE(mock.clients.size(), std::size_t(2));
	}

	void corrections() {
		QStringList texts;
		MockService mock([&texts](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				MockService::send(client, "session.updated");
			} else if (type == "conversation.item.create") {
				texts << message["item"].toObject()["content"].toArray()[0].toObject()["text"].toString();
			} else if (type == "response.create") {
				MockService::send(client, "response.output_text.delta",
								  { { "delta", QString("Translation %1").arg(texts.size()) } });
				MockService::send(client, "response.done");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url(), { { "speakLanguage", "fr" } });
		QTcpSocket page;
		fixture.listen(page);
		fixture.request("POST", "/api/speak", { { "active", true } });
		fixture.speakIntoMicrophone(500);
		fixture.request("POST", "/api/speak", { { "active", false } });
		const auto caption = [&fixture]() { return fixture.state()["captions"].toArray()[0].toObject(); };
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTRY_VERIFY(caption()["final"].toBool());
		QVERIFY(fixture.state()["canRetranslate"].toBool());

		// The language that has been selected in the meantime doesn't matter
		fixture.request("POST", "/api/config", { { "speakLanguage", "es" } });
		const QJsonValue id = caption()["id"];
		fixture.request("POST", "/api/retranslate", { { "id", id }, { "source", "轻拦" } });
		QTRY_COMPARE(caption()["target"].toString(), QStringLiteral("Translation 1"));
		QCOMPARE(texts, QStringList{ "轻拦" });
		QCOMPARE(caption()["source"].toString(), QStringLiteral("轻拦"));
		QCOMPARE(caption()["language"].toString(), QStringLiteral("fr"));
		QCOMPARE(caption()["id"], id);
		QTRY_VERIFY(caption()["final"].toBool());
		QCOMPARE(fixture.state()["captions"].toArray().size(), 1);

		fixture.request("POST", "/api/edit", { { "id", id }, { "target", "Dictor" } });
		QCOMPARE(caption()["target"].toString(), QStringLiteral("Dictor"));
		QVERIFY(caption()["edited"].toBool());
	}

	void correctionsInAnotherLanguage() {
		int requests = 0;
		MockService mock([&requests](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				// The last session takes longer, so that several corrections are waiting for it
				QTcpSocket *socket = client.socket;
				QTimer::singleShot(requests < 4 ? 0 : 500, socket, [socket]() {
					MockService::Client target;
					target.socket = socket;
					MockService::send(target, "session.updated");
				});
			} else if (type == "response.create") {
				++requests;
				if (requests == 2) {
					// The second utterance takes a while
					return;
				}
				if (requests == 4) {
					MockService::close(client, 1011, "Internal error");
					return;
				}
				MockService::send(client, "response.output_text.delta", { { "delta", QString::number(requests) } });
				MockService::send(client, "response.done");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		const auto speak = [&fixture](const QString &language) {
			fixture.request("POST", "/api/config", { { "speakLanguage", language } });
			fixture.request("POST", "/api/speak", { { "active", true } });
			fixture.speakIntoMicrophone(500);
			fixture.request("POST", "/api/speak", { { "active", false } });
		};
		const auto caption = [&fixture](int index) {
			// Unlike the operator, at() is safe if there is no such caption yet
			return fixture.state()["captions"].toArray().at(index).toObject();
		};
		speak("fr");
		QTRY_COMPARE(caption(0)["target"].toString(), QStringLiteral("1"));
		speak("es");
		QTRY_COMPARE(requests, 2);

		// Has an own connection and doesn't disturb the pending utterance
		fixture.request("POST", "/api/retranslate", { { "id", caption(0)["id"] }, { "source", "a" } });
		QTRY_COMPARE(caption(0)["target"].toString(), QStringLiteral("3"));
		QTRY_VERIFY(caption(0)["final"].toBool());
		QVERIFY(!caption(1)["final"].toBool());

		// Must not be ignored silently
		fixture.request("POST", "/api/retranslate", { { "id", caption(1)["id"] }, { "source", "x" } });
		QTRY_VERIFY(fixture.state()["status"].toObject()["message"].toString().contains("still being translated"));
		QCOMPARE(requests, 3);

		// Failures must not destroy what is already there
		fixture.request("POST", "/api/retranslate", { { "id", caption(0)["id"] }, { "source", "b" } });
		QTRY_COMPARE(requests, 4);
		QTRY_VERIFY(caption(0)["final"].toBool());
		QCOMPARE(caption(0)["target"].toString(), QStringLiteral("3"));
		QCOMPARE(caption(0)["source"].toString(), QStringLiteral("a"));

		// The last correction wins
		fixture.request("POST", "/api/retranslate", { { "id", caption(0)["id"] }, { "source", "c" } });
		fixture.request("POST", "/api/retranslate", { { "id", caption(0)["id"] }, { "source", "d" } });
		QTRY_COMPARE_WITH_TIMEOUT(requests, 6, 15000);
		QTRY_VERIFY(caption(0)["final"].toBool());
		QCOMPARE(caption(0)["source"].toString(), QStringLiteral("d"));
		QCOMPARE(caption(0)["target"].toString(), QStringLiteral("6"));
	}

	void endlessTranslation() {
		// The model repeats itself as long as the connection is open
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message.contains("setup")) {
				MockService::send(client, QJsonObject{ { "setupComplete", QJsonObject() } });
				QTimer *timer      = new QTimer(client.socket);
				QTcpSocket *socket = client.socket;
				connect(timer, &QTimer::timeout, socket, [socket]() {
					MockService::Client target;
					target.socket = socket;
					MockService::send(
						target, { { "serverContent",
									QJsonObject{ { "outputTranscription", QJsonObject{ { "text", "la " } } } } } });
				});
				timer->start(1000);
			}
		});
		Fixture fixture;
		fixture.configure("gemini", "gemini-4-live-translate", mock.url(), { { "lanes", 1 } });
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("running"));
		fixture.speak(1, 400);
		QTRY_VERIFY_WITH_TIMEOUT(
			!mock.clients.empty() && mock.clients[0]->socket->state() == QAbstractSocket::UnconnectedState, 35000);
		QVERIFY(fixture.state()["captions"].toArray().last().toObject()["final"].toBool());
	}

	void ownSpeechModel() {
		QCOMPARE(Protocol::ownSpeechModel("gemini", "gemini-4-live-translate"), QStringLiteral("gemini-4-live"));
		QCOMPARE(Protocol::ownSpeechModel("gemini", "gemini-live-1"), QStringLiteral("gemini-live-1"));
		QCOMPARE(Protocol::ownSpeechModel("openai", "gpt-realtime-translate"), QStringLiteral("gpt-realtime-2.1"));
		QCOMPARE(Protocol::ownSpeechModel("qwen", "qwen3.8-livetranslate-flash-realtime"),
				 QStringLiteral("qwen3.8-livetranslate-flash-realtime"));
	}

	void unsupportedDirection() {
		Fixture fixture;
		fixture.configure("gemini", "gemini-live-1", {}, { { "direction", "both" } });
		QCOMPARE(fixture.state()["config"].toObject()["direction"].toString(), QStringLiteral("both"));
		fixture.configure("gemini", "gemini-4-live-translate", {});
		QCOMPARE(fixture.state()["config"].toObject()["direction"].toString(), QStringLiteral("toMine"));
	}

	void rejectedByStatus() {
		MockService mock(
			[](MockService::Client &, const QJsonObject &) {},
			"HTTP/1.1 401 Unauthorized\r\nContent-Length: 33\r\n\r\n{\"error\":{\"message\":\"Wrong key\"}}");
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("error"));
		QCOMPARE(fixture.state()["status"].toObject()["message"].toString(), QStringLiteral("Wrong key"));
		QVERIFY(!fixture.service.isRunning());
	}

	void rejectedByCloseCode() {
		// This is how Gemini reacts to an invalid key
		MockService mock([](MockService::Client &client, const QJsonObject &) {
			MockService::close(client, 1007, "API key not valid");
		});
		Fixture fixture;
		fixture.configure("gemini", "gemini-live-1", mock.url());
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("error"));
		QCOMPARE(fixture.state()["status"].toObject()["message"].toString(), QStringLiteral("API key not valid"));
	}

	void unknownProvider() {
		// The settings of a client that supports a provider which this one doesn't know
		Fixture fixture(60000, R"({"provider":"removed","lanes":"2"})");
		QCOMPARE(fixture.state()["config"].toObject()["provider"].toString(), QStringLiteral("gemini"));
		QCOMPARE(fixture.state()["config"].toObject()["lanes"].toInt(), 2);
	}

	void acceptedAndClosed() {
		// Exceeded quotas might only be reported after the session was accepted
		MockService mock([](MockService::Client &client, const QJsonObject &) {
			MockService::send(client, "session.updated");
			MockService::close(client, 1011, "Quota exceeded");
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		fixture.speak(1, 500);
		QTest::qWait(4000);
		// After 0 s, 0.5 s, 1.5 s and 3.5 s
		QVERIFY2(mock.clients.size() <= 5, qPrintable(QString::number(mock.clients.size())));
		QCOMPARE(fixture.state()["status"].toObject()["message"].toString(), QStringLiteral("Quota exceeded"));
	}

	void deadConnection() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message.contains("setup")) {
				MockService::send(client, QJsonObject{ { "setupComplete", QJsonObject() } });
			}
		});
		Fixture fixture;
		fixture.configure("gemini", "gemini-4-live-translate", mock.url(), { { "lanes", 1 } });
		fixture.request("POST", "/api/start");
		fixture.speak(1, 400);
		QTest::qWait(1000);
		fixture.speak(1, 400);
		QTRY_VERIFY_WITH_TIMEOUT(!fixture.state()["status"].toObject()["message"].toString().isEmpty(), 15000);
		QCOMPARE(mock.clients.size(), std::size_t(2));
	}

	void fewerLanes() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url(), { { "lanes", 3 } });
		fixture.request("POST", "/api/start");
		for (quint32 session = 1; session <= 3; ++session) {
			fixture.speak(session, 400);
		}
		QTRY_COMPARE(mock.clients.size(), std::size_t(3));
		fixture.request("POST", "/api/config", { { "lanes", 1 } });
		for (quint32 session = 1; session <= 3; ++session) {
			fixture.speak(session, 400);
		}
		QTest::qWait(1500);
		QCOMPARE(mock.clients.size(), std::size_t(4));
	}

	void destructionWithOpenPage() {
		QTcpSocket page;
		{
			Fixture fixture;
			fixture.listen(page);
		}
		QTRY_COMPARE(page.state(), QAbstractSocket::UnconnectedState);
	}

	void unattended() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			}
		});
		Fixture fixture(500);
		fixture.configure("custom", "model", mock.url());

		auto page = std::make_unique< QTcpSocket >();
		fixture.listen(*page);
		fixture.request("POST", "/api/start");
		QTest::qWait(1000);
		QVERIFY(fixture.service.isRunning());

		page.reset();
		QTRY_VERIFY(!fixture.service.isRunning());
	}

	void statusAfterChange() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			}
		});
		Fixture fixture;
		QTcpSocket page;
		fixture.configure("custom", "model", mock.url());
		fixture.listen(page);
		QByteArray events;
		const auto isShownAsRunning = [&]() {
			events += page.readAll();
			return events.contains(R"("state":"running")");
		};
		fixture.request("POST", "/api/start");
		QTRY_VERIFY(isShownAsRunning());
		// Leads to a new session. The page has to be told that it is established.
		events.clear();
		fixture.request("POST", "/api/config", { { "customTerms", "a=b" } });
		QTRY_VERIFY(isShownAsRunning());
	}

	void duplicateStreams() {
		// Grok might send the text under both names
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			} else if (message["type"].toString() == "response.create") {
				for (const char *text : { "a", "b" }) {
					MockService::send(client, "response.text.delta", { { "delta", text } });
					MockService::send(client, "response.output_text.delta", { { "delta", text } });
				}
				MockService::send(client, "response.done");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		fixture.speak(1, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());
		QCOMPARE(fixture.state()["captions"].toArray()[0].toObject()["target"].toString(), QStringLiteral("ab"));
	}

	void lateAnswer() {
		// The answer to the first utterance takes longer than the client is willing to wait
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			} else if (message["type"].toString() == "response.create") {
				static int count   = 0;
				const QString text = QString::number(++count);
				QTcpSocket *socket = client.socket;
				QTimer::singleShot(count == 1 ? 11000 : 0, socket, [socket, text]() {
					MockService::Client target;
					target.socket = socket;
					MockService::send(target, "response.output_text.delta", { { "delta", text } });
					MockService::send(target, "response.done");
				});
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url(), { { "lanes", 1 } });
		fixture.request("POST", "/api/start");
		fixture.speak(1, 400);
		QTest::qWait(1000);
		fixture.speak(2, 400);
		QTRY_VERIFY_WITH_TIMEOUT(mock.clients.size() == 2, 14000);
		QTest::qWait(1500);
		const QJsonArray captions = fixture.state()["captions"].toArray();
		QCOMPARE(captions.size(), 1);
		QCOMPARE(captions[0].toObject()["speaker"].toString(), QStringLiteral("User 2"));
		QCOMPARE(captions[0].toObject()["target"].toString(), QStringLiteral("2"));
	}

	void speechDuringOutage() {
		qsizetype received = 0;
		MockService mock([&received](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				MockService::send(client, "session.updated");
			} else if (type == "input_audio_buffer.append") {
				received += QByteArray::fromBase64(message["audio"].toString().toLatin1()).size();
			}
		});
		mock.connected = [&mock](MockService::Client &client) {
			if (mock.clients.size() <= 3) {
				MockService::close(client, 1011, "Internal error");
			}
		};
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		fixture.speak(1, 2000);
		// 24000 samples per second with 2 bytes each
		QTRY_VERIFY(received >= 1900 * 48);
		QCOMPARE(qRound(fixture.state()["statistics"].toObject()["seconds"].toDouble()), 2);
	}

	void singleSessionAllowed() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			} else if (message["type"].toString() == "response.create") {
				MockService::send(client, "response.output_text.delta", { { "delta", "x" } });
				MockService::send(client, "response.done");
			}
		});
		// 1007 leads to an error if the very first session is refused. Only a session that is open counts: the first
		// one may end, e.g. when the machine is slow, and then the next one has to be accepted.
		mock.connected = [&mock](MockService::Client &client) {
			const bool isAnotherOpen =
				std::any_of(mock.clients.begin(), mock.clients.end(), [&client](const auto &other) {
					return other.get() != &client && other->upgraded
						   && other->socket->state() == QAbstractSocket::ConnectedState;
				});
			if (isAnotherOpen) {
				MockService::close(client, 1007, "Too many sessions");
			}
		};
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("running"));
		for (int i = 0; i < 3; ++i) {
			fixture.speak(1, 300);
			fixture.speak(2, 300);
			QTest::qWait(500);
		}
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 6);
		QCOMPARE(fixture.statusName(), QStringLiteral("running"));
	}

	void ownSpeech() {
		QStringList instructions;
		qsizetype received = 0;
		MockService mock([&](MockService::Client &client, const QJsonObject &message) {
			const QString type = message["type"].toString();
			if (type == "session.update") {
				instructions << message["session"].toObject()["instructions"].toString();
				MockService::send(client, "session.updated");
			} else if (type == "input_audio_buffer.append") {
				received += QByteArray::fromBase64(message["audio"].toString().toLatin1()).size();
			} else if (type == "response.create") {
				MockService::send(client, "response.output_audio_transcript.delta", { { "delta", "Bonjour" } });
				MockService::send(client, "response.done");
			}
		});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url(),
						  { { "speakLanguage", "fr" }, { "customTerms", "CFNI=x\nGoon" } });
		QTcpSocket page;
		fixture.listen(page);

		// Nothing is recorded without being asked to
		fixture.speakIntoMicrophone(500);
		QTest::qWait(300);
		QVERIFY(mock.clients.empty());

		// Doesn't depend on the translation of the others
		fixture.request("POST", "/api/speak", { { "active", true } });
		QVERIFY(fixture.isMicrophoneOpen);
		QVERIFY(fixture.isSuppressed);
		QVERIFY(!fixture.service.isRunning());
		fixture.speakIntoMicrophone(1000);
		fixture.request("POST", "/api/speak", { { "active", false } });
		// Until the last bit of audio has arrived
		QVERIFY(fixture.isSuppressed);
		QTRY_VERIFY(!fixture.isMicrophoneOpen);
		QVERIFY(!fixture.isSuppressed);
		// Must not have an effect anymore
		fixture.speakIntoMicrophone(1000);

		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());
		const QJsonObject caption = fixture.state()["captions"].toArray()[0].toObject();
		QVERIFY(caption["own"].toBool());
		QCOMPARE(caption["language"].toString(), QStringLiteral("fr"));
		QCOMPARE(caption["target"].toString(), QStringLiteral("Bonjour"));
		// 24000 samples per second with 2 bytes each, minus the delay of the resampler and an incomplete frame
		QVERIFY2(received > 960 * 48 && received <= 1000 * 48, qPrintable(QString::number(received)));

		QCOMPARE(instructions.size(), 1);
		QVERIFY(instructions[0].contains("into French"));
		QVERIFY(instructions[0].contains("Goon = Goon"));
		QVERIFY(!instructions[0].contains("CFNI"));

		// Another language requires a new session
		fixture.request("POST", "/api/config", { { "speakLanguage", "es" } });
		fixture.request("POST", "/api/speak", { { "active", true } });
		fixture.speakIntoMicrophone(500);
		fixture.request("POST", "/api/speak", { { "active", false } });
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 2);
		QVERIFY(instructions[1].contains("into Spanish"));
	}

	void ownSpeechWithoutPage() {
		MockService mock([](MockService::Client &, const QJsonObject &) {});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		// Another page doesn't matter
		QTcpSocket page;
		fixture.listen(page);

		fixture.request("POST", "/api/speak", { { "active", true } });
		for (int i = 0; i < 4; ++i) {
			QTest::qWait(1000);
			fixture.request("POST", "/api/speak", { { "active", true } });
			QVERIFY(fixture.isMicrophoneOpen);
			QVERIFY(fixture.isSuppressed);
		}
		// The page disappeared while the button was being held
		QTRY_VERIFY(!fixture.isMicrophoneOpen);
		QTRY_VERIFY(!fixture.isSuppressed);
	}

	void ownSpeechWithWrongKey() {
		MockService mock([](MockService::Client &, const QJsonObject &) {},
						 "HTTP/1.1 401 Unauthorized\r\nContent-Length: 9\r\n\r\nWrong key");
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/speak", { { "active", true } });
		QTRY_VERIFY(!fixture.isMicrophoneOpen);
		QCOMPARE(fixture.state()["status"].toObject()["message"].toString(), QStringLiteral("Wrong key"));
		// The user still believes not to be heard
		QTest::qWait(500);
		QVERIFY(fixture.isSuppressed);
		fixture.request("POST", "/api/speak", { { "active", true } });
		QVERIFY(!fixture.isMicrophoneOpen);
		fixture.request("POST", "/api/speak", { { "active", false } });
		QTRY_VERIFY(!fixture.isSuppressed);
	}

	void ownSpeechWithoutKey() {
		Fixture fixture;
		fixture.request("POST", "/api/speak", { { "active", true } });
		QVERIFY(!fixture.isMicrophoneOpen);
		QTest::qWait(500);
		QVERIFY(fixture.isSuppressed);
		fixture.request("POST", "/api/speak", { { "active", false } });
		QTRY_VERIFY(!fixture.isSuppressed);
	}

	void ownSpeechPressedAgain() {
		MockService mock([](MockService::Client &, const QJsonObject &) {});
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/speak", { { "active", true } });
		for (int i = 0; i < 3; ++i) {
			fixture.request("POST", "/api/speak", { { "active", false } });
			fixture.request("POST", "/api/speak", { { "active", true } });
		}
		// There must not be any gap
		QCOMPARE(fixture.releases, 0);
		QVERIFY(fixture.isMicrophoneOpen);
	}

	void reconnect() {
		MockService mock([](MockService::Client &client, const QJsonObject &message) {
			if (message["type"].toString() == "session.update") {
				MockService::send(client, "session.updated");
			} else if (message["type"].toString() == "response.create") {
				MockService::send(client, "response.output_text.delta", { { "delta", "x" } });
				MockService::send(client, "response.done");
			}
		});
		// The first connection breaks down
		mock.connected = [&mock](MockService::Client &client) {
			if (mock.clients.size() == 1) {
				MockService::close(client, 1011, "Internal error");
			}
		};
		Fixture fixture;
		fixture.configure("custom", "model", mock.url());
		fixture.request("POST", "/api/start");
		QTRY_COMPARE(fixture.statusName(), QStringLiteral("running"));
		QCOMPARE(mock.clients.size(), std::size_t(2));

		// The service ends the idle session, which must not be noticeable
		MockService::close(*mock.clients[1], 1000, {});
		fixture.speak(1, 400);
		QTRY_COMPARE(fixture.state()["captions"].toArray().size(), 1);
		QTRY_VERIFY(fixture.state()["captions"].toArray()[0].toObject()["final"].toBool());
	}
};

QTEST_MAIN(TestLiveTranslate)
#include "TestLiveTranslate.moc"
