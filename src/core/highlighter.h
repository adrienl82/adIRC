// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QRegularExpression>
#include <QStringList>

// What makes a message a highlight besides the user's nick: words they
// chose, and the people whose messages never are (bots, services).
//
// Words: one per line, found as whole words, in any case, with the * and ?
// wildcards ("adirc*", "release?"); a line may hold several words, found
// together ("good morning"). A line written /like this/ is a regular
// expression, found anywhere in the message, in any case.
//
// Not from: nicks, or nick!user@host masks with the * and ? wildcards, as
// for /ignore ("ChanServ", "*!*@services.*").
class Highlighter
{
public:
    // The lines that cannot be used are left out, and listed in errors()
    void setWords(const QStringList &lines);
    void setExceptions(const QStringList &lines);

    // As given, without blank lines
    QStringList words() const { return m_words; }
    QStringList exceptions() const { return m_exceptions; }
    // The lines of words that cannot be used, each with why
    QStringList errors() const { return m_errors; }

    // Whether a message (without its formatting) holds one of the words
    bool matches(const QString &text) const;
    // Whether the messages of nick!user@host are never highlights
    bool isExempt(const QString &address) const;

    // Whether a line is a regular expression (/.../) rather than words
    static bool isPattern(const QString &line);

private:
    QStringList m_words;
    QStringList m_exceptions;
    QStringList m_masks; // the exceptions as full masks
    QStringList m_errors;
    QRegularExpression m_wordPattern; // all the words; invalid when there are none
    QList<QRegularExpression> m_patterns;
};
