// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

class QObject;

// The language of the interface: English, that of the sources, or one of the
// translations built into adIRC (translations/adirc_<code>.ts, compiled into
// the resources as :/i18n/adirc_<code>.qm), with Qt's own texts in the same
// language where Qt has them.
namespace Language {

// The languages adIRC speaks, English first: "en", "fr"...
QStringList available();
// The first of the system's languages that adIRC speaks, or English
QString systemLanguage();
// The language a setting (view/language) means: itself if adIRC speaks it,
// the system's otherwise ("system")
QString resolve(const QString &setting);
// The name of a language in that language: "English", "Français"
QString nativeName(const QString &code);
// Installs the translations of the language a setting means, in place of
// those of the language before; returns that language
QString apply(const QString &setting);
// The language last applied ("en" before)
QString current();
// Takes away the translations an object installed, its QTranslator
// children: those of QQmlApplicationEngine, which installs Qt's own in the
// system's language when it loads its first file, whatever the language
// applied (TLS errors in French with the interface in English)
void removeTranslationsOf(const QObject *owner);

} // namespace Language
