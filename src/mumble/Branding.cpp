// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Branding.h"

#include <cstring>
#include <utility>

namespace Branding {

namespace {
	const char ORIGINAL_NAME[] = "Mumble";

	/// Parts of source texts that are about something other than this client
	const char *const ABOUT_THE_ORIGINAL[] = {
		"Based on Mumble", "Mumble server",     "Mumble Server",        "Mumble services",
		"Mumble project",  "Mumble developers", "anonymous statistics",
	};

	bool isAboutTheOriginal(const char *sourceText) {
		for (const char *part : ABOUT_THE_ORIGINAL) {
			if (std::strstr(sourceText, part)) {
				return true;
			}
		}
		return false;
	}
} // namespace

Translator::Translator(QList< const QTranslator * > translators, QObject *parent)
	: QTranslator(parent), m_translators(std::move(translators)) {
}

QString Translator::translate(const char *context, const char *sourceText, const char *disambiguation, int n) const {
	// Without a result, Qt goes on to the other translators
	if (!sourceText || !std::strstr(sourceText, ORIGINAL_NAME) || isAboutTheOriginal(sourceText)) {
		return {};
	}

	QString text;
	for (const QTranslator *translator : m_translators) {
		text = translator->translate(context, sourceText, disambiguation, n);
		if (!text.isNull()) {
			break;
		}
	}
	if (text.isNull()) {
		text = QString::fromUtf8(sourceText);
	}
	return text.replace(QLatin1String(ORIGINAL_NAME), name());
}

} // namespace Branding
