// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringView>

// The words of what the user writes that a dictionary checks, line by line.
// Only the text of a command is read: that of /me, /quit, /away, /msg,
// /notice, /query and /kick after their target, /part and /topic after their
// channel, none of the others. Left out: links, addresses and mentions (@),
// channels, paths, domains, files and versions (example.org, v1.2), code
// between backticks, words with a digit or an underscore, of one letter, in
// capitals (IRC) or with a capital inside (adIRC), and the scripts written
// without spaces (Chinese, Japanese, Thai...).
namespace SpellText {

struct Word
{
    qsizetype start = 0;
    qsizetype length = 0;
    // As written, apostrophes and hyphens inside
    QString text;

    qsizetype end() const { return start + length; }
    bool operator==(const Word &) const = default;
};

QList<Word> words(const QString &text);

// Where the text of a line starts: 0, 1 after "//", that of a command after
// its arguments; -1 for a command that has none to read
qsizetype textStart(QStringView line);

// An apostrophe (' or ’) or a hyphen (- or ‐) inside a word
bool isApostrophe(QChar c);
bool isHyphen(QChar c);

} // namespace SpellText
