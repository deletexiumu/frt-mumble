// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_PROTOCOL_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_PROTOCOL_H_

#include "WebSocketClient.h"

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QUrl>

#include <memory>

class QJsonObject;

namespace LiveTranslate {

struct SessionConfig {
	QString provider;
	QString baseUrl;
	QString model;
	QString apiKey;
	/// Empty for the default voice
	QString voice;
	/// BCP 47 code of the language to translate into. Ignored by models that follow the instructions instead.
	QString targetLanguage;
	/// Whether spoken translations are wanted. Some models always produce them.
	bool wantAudio = false;
	/// Use the session format of the OpenAI Realtime beta, which some self-hosted servers still expect
	bool betaFormat = false;
	/// Prompt for models that can be instructed
	QString instructions;
	/// Terms and their translations
	QList< QPair< QString, QString > > phrases;

	bool operator==(const SessionConfig &) const = default;
};

struct ServerEvent {
	enum class Type {
		/// The session accepts audio
		Ready,
		/// The server assigned an ID (item) to the utterance that it is currently receiving
		Item,
		/// text continues the transcript of the speech
		SourceDelta,
		/// text replaces the transcript of the speech
		SourceSnapshot,
		/// text continues the translation
		TargetDelta,
		/// text replaces the translation
		TargetSnapshot,
		/// audio continues the spoken translation (16-bit mono at 24 kHz)
		Audio,
		/// The translation of the current utterance is complete
		TurnComplete,
		/// The server is about to end the session
		GoAway,
		/// text describes the problem
		Error,
	};

	Type type;
	QString text     = {};
	QString item     = {};
	QByteArray audio = {};
	/// Tells apart events that carry the same translation
	QString stream = {};
};

/// What a model can do. Used to offer only the options that have an effect.
struct Capabilities {
	/// Translates between two languages depending on what is being spoken
	bool bidirectional = false;
	/// Respects the glossary
	bool glossary = false;
	/// Can omit the spoken translation
	bool textOnly = false;
	bool voice    = false;
	/// Distinguishes regional variants such as Simplified and Traditional Chinese
	bool regions = true;
};

/// Rough price in USD per minute
struct Pricing {
	double input  = 0;
	double output = 0;
};

struct ProviderInfo {
	QString id;
	QString name;
	QString baseUrl;
	/// The first one is the default. Others can be entered as well.
	QStringList models;
	QString keyUrl;
	bool needsKey;
	/// A model that translates complete utterances. Empty if there is none or if all of them do.
	QString conversationModel = {};
};

/// Translates between the events of a live API and those of Mumble. Doesn't perform any I/O.
class Protocol {
public:
	/// Providers in the order in which they are offered
	static const QList< ProviderInfo > &providers();
	static const ProviderInfo *provider(const QString &id);
	static Capabilities capabilities(const QString &provider, const QString &model);
	static Pricing pricing(const QString &provider, const QString &model);

	/// @returns The model for translating what the user prepares to say. Accuracy matters more than speed then, so that
	/// the models that translate while listening are avoided.
	static QString ownSpeechModel(const QString &provider, const QString &model);

	/// The address of the list of models that the service offers. It accepts the same headers as url().
	static QUrl modelsUrl(const SessionConfig &config);
	/// @returns The models of the list that can be used for translating live
	static QStringList parseModels(const QString &provider, const QByteArray &list);

	/// @returns The protocol for the configured provider and model or nullptr if there is none
	static std::unique_ptr< Protocol > create(const SessionConfig &config);

	explicit Protocol(const SessionConfig &config) : m_config(config) {}
	virtual ~Protocol() = default;

	virtual QUrl url() const = 0;
	virtual Headers headers() const;
	/// Messages that have to be sent once the connection is established
	virtual QList< QByteArray > open() const = 0;
	/// Messages that have to be sent before the first audio of an utterance
	virtual QList< QByteArray > beginSpeech() const { return {}; }
	/// @param pcm 16-bit mono audio at inputRate()
	virtual QByteArray audio(const QByteArray &pcm) const = 0;
	/// Messages that have to be sent after the last audio of an utterance
	virtual QList< QByteArray > endSpeech() const { return {}; }
	/// Messages that let the model translate a text instead of speech. Empty if it isn't able to.
	virtual QList< QByteArray > translateText(const QString &) const { return {}; }
	virtual QList< ServerEvent > parse(const QByteArray &message) const = 0;

	virtual unsigned int inputRate() const { return 24000; }
	/// Silence that has to follow an utterance in order for the model to finish the translation. Models without turns
	/// receive silence until they are done instead.
	virtual int trailingSilenceMs() const { return 0; }
	/// Whether the model reports the end of a translation. If not, it has to be guessed.
	virtual bool hasTurns() const { return true; }
	/// Time without any speech after which the connection is closed. Has to be below the inactivity timeouts of the
	/// services, the shortest of which is two minutes.
	virtual int idleTimeoutMs() const { return 90 * 1000; }
	/// Whether the translation starts before the utterance has ended
	virtual bool isStreaming() const { return false; }

protected:
	const SessionConfig m_config;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_PROTOCOL_H_
