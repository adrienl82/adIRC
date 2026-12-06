// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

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

} // namespace Language
