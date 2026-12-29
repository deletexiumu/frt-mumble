// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_BRANDING_H_
#define MUMBLE_MUMBLE_BRANDING_H_

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QTranslator>

/// The name of this client. The strings in the source code and in the translations keep saying "Mumble" so
/// that changes of the original project can be merged. Where users see them, Translator puts in our name.
namespace Branding {

inline QString name() {
	return QStringLiteral("frtble");
}

/// Replaces the name of the original client in translated texts. Texts about the original project, its
/// protocol or its servers stay as they are.
class Translator : public QTranslator {
public:
	/// @param translators The translators to get the texts from, the preferred ones first. They must outlive
	///   this object. Texts that none of them knows are taken from the source code.
	explicit Translator(QList< const QTranslator * > translators, QObject *parent = nullptr);

	bool isEmpty() const override { return false; }
	QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
					  int n = -1) const override;

private:
	QList< const QTranslator * > m_translators;
};

} // namespace Branding

#endif // MUMBLE_MUMBLE_BRANDING_H_
