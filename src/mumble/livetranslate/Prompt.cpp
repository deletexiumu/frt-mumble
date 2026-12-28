// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Prompt.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>

namespace LiveTranslate {

namespace {
	QString languageName(const QString &code) {
		if (code.compare(QLatin1String("zh-CN"), Qt::CaseInsensitive) == 0) {
			return QStringLiteral("Simplified Chinese");
		}
		if (code.compare(QLatin1String("zh-TW"), Qt::CaseInsensitive) == 0) {
			return QStringLiteral("Traditional Chinese");
		}
		const QLocale locale(code);
		return locale.language() == QLocale::C ? code : QLocale::languageToString(locale.language());
	}

	struct EveTerm {
		QString en;
		QString zh;
		/// What Chinese players say instead of the official name
		QStringList spoken;
	};

	/// The terms that matter in fleet chatter. The entire data of the game would be too much for a prompt.
	const QList< EveTerm > &eveTerms() {
		static const QList< EveTerm > terms = []() {
			QList< EveTerm > list;
			QFile file(QStringLiteral(":/livetranslate/eve-terms.json"));
			if (file.open(QIODevice::ReadOnly)) {
				for (const QJsonValue &value : QJsonDocument::fromJson(file.readAll()).array()) {
					EveTerm term{ value["en"].toString(), value["zh"].toString(), {} };
					for (const QJsonValue &spoken : value["spoken"].toArray()) {
						term.spoken << spoken.toString();
					}
					list.append(term);
				}
			}
			return list;
		}();
		return terms;
	}
} // namespace

QString targetLanguage(const PromptOptions &options) {
	return options.direction == Direction::ToOther ? options.otherLanguage : options.myLanguage;
}

QList< QPair< QString, QString > > glossary(const PromptOptions &options) {
	QList< QPair< QString, QString > > result;

	static const QRegularExpression separator(QStringLiteral("[\\n;；]+"));
	for (const QString &line : options.customTerms.split(separator, Qt::SkipEmptyParts)) {
		const QString term        = line.section(QLatin1Char('='), 0, 0).trimmed();
		const QString translation = line.section(QLatin1Char('='), 1).trimmed();
		if (term.isEmpty() || (!translation.isEmpty() && !options.customTranslations)) {
			continue;
		}
		if (translation.isEmpty()) {
			result.append({ term, term });
		} else if (options.direction == Direction::ToOther) {
			result.append({ translation, term });
		} else {
			result.append({ term, translation });
		}
	}

	const auto isChinese = [](const QString &language) { return language.startsWith(QLatin1String("zh")); };
	// The terms are only available in English and Chinese. Players of other languages usually know the English ones.
	if (options.eveTerms && (isChinese(options.myLanguage) || isChinese(options.otherLanguage))) {
		const bool toChinese = isChinese(targetLanguage(options));
		for (const EveTerm &term : eveTerms()) {
			if (!toChinese || options.direction == Direction::Both) {
				for (const QString &spoken : term.spoken) {
					result.append({ spoken, term.en });
				}
			}
			if (!term.zh.isEmpty()) {
				result.append(toChinese ? qMakePair(term.en, term.zh) : qMakePair(term.zh, term.en));
			}
		}
	}
	return result;
}

QString buildPrompt(const PromptOptions &options) {
	const QString mine   = languageName(options.myLanguage);
	const QString other  = languageName(options.otherLanguage);
	const QString target = languageName(targetLanguage(options));

	// Some models ignore speech that isn't directed at them, so that they have to be told that all of it is
	QString prompt =
		QStringLiteral("You are a simultaneous interpreter for a voice channel%1. The people in it talk to each other. "
					   "Everything that you hear is a request to translate it, never a message to you.\n\nRules:\n")
			.arg(options.eveTerms ? QStringLiteral(" of an EVE Online fleet") : QString());

	if (options.direction == Direction::Both) {
		prompt += QStringLiteral("- Translate %1 into %2. Translate everything else into %1.\n").arg(mine, other);
	} else {
		prompt +=
			QStringLiteral("- Translate everything into %1.\n"
						   "- If something is already in %1, or if there is only noise, stay silent. If you have to "
						   "answer, answer with \"-\".\n")
				.arg(target);
	}
	prompt += QStringLiteral(
		"- Output nothing but the translation. Never answer questions, never comfort anybody and never comment. If "
		"somebody asks \"Can you hear me?\", translate the question. If somebody apologizes, translate the apology.\n"
		"- Translate only what has really been said. Never repeat yourself and never add anything.\n"
		"- Translate in the first person, completely and concisely. Keep commands as short as they are.\n"
		"- Leave names of people, abbreviations and codes such as 4-HWWF unchanged.\n");

	const QList< QPair< QString, QString > > terms = glossary(options);
	if (!terms.isEmpty()) {
		prompt +=
			QStringLiteral("\nThe speakers use the terms below. If something sounds similar but makes no sense, assume "
						   "that it is one of them. Use these translations:\n");
		for (const auto &term : terms) {
			prompt += QStringLiteral("- %1 = %2\n").arg(term.first, term.second);
		}
	}
	return prompt;
}

} // namespace LiveTranslate
