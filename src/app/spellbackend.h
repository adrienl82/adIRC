// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

#include <memory>

// A spell checker of the system: Windows' (ISpellChecker), that of macOS
// (NSSpellChecker), Hunspell's dictionaries elsewhere. Used from the thread
// that made it.
class SpellBackend
{
public:
    virtual ~SpellBackend() = default;

    // The dictionaries there, as language tags: "en-US", "fr-FR", "fr"
    virtual QStringList languages() const = 0;
    // The dictionary used from now on, one of languages(); false if it
    // cannot be
    virtual bool setLanguage(const QString &tag) = 0;
    // A word alone, in the dictionary set
    virtual bool isCorrect(const QString &word) = 0;
    // What a word could be, the likeliest first
    virtual QStringList suggestions(const QString &word) = 0;

    // That of the system, nullptr where there is none
    static std::unique_ptr<SpellBackend> createSystem();
};
