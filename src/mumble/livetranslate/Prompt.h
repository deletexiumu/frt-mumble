// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_PROMPT_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_PROMPT_H_

#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QString>

namespace LiveTranslate {

enum class Direction {
	/// Everything is translated into the language of the user
	ToMine,
	/// The language of the user is translated into the other one and vice versa
	Both,
	/// Everything is translated into the other language
	ToOther,
};

struct PromptOptions {
	Direction direction = Direction::ToMine;
	/// BCP 47 codes
	QString myLanguage;
	QString otherLanguage;
	/// Whether to include the terms of EVE Online
	bool eveTerms = false;
	/// One term per line, optionally followed by "=" and its translation
	QString customTerms;
};

QString targetLanguage(const PromptOptions &options);

/// @returns Terms and their translations. Terms that must not be translated are mapped to themselves.
QList< QPair< QString, QString > > glossary(const PromptOptions &options);

QString buildPrompt(const PromptOptions &options);

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_PROMPT_H_
