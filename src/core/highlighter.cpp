// SPDX-License-Identifier: GPL-3.0-or-later
#include "highlighter.h"

#include "ignorelist.h"

#include <QCoreApplication>

#include <algorithm>

namespace {

// A word is found when it is not part of a longer one: no letter, digit or _
// just before or after it
const QString kBefore = QStringLiteral("(?<![\\p{L}\\p{N}_])");
const QString kAfter = QStringLiteral("(?![\\p{L}\\p{N}_])");

constexpr QRegularExpression::PatternOptions kOptions =
    QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption;

// The * and ? wildcards stand for characters of the same word or phrase
// (anything but spaces); the rest for itself
QString wildcardPattern(const QString &word)
{
    QString pattern, literal;
    const auto flush = [&] {
        pattern += QRegularExpression::escape(literal);
        literal.clear();
    };
    for (const QChar c : word) {
        if (c == u'*' || c == u'?') {
            flush();
            pattern += c == u'*' ? QStringLiteral("\\S*") : QStringLiteral("\\S");
        } else {
            literal += c;
        }
    }
    flush();
    return pattern;
}

QString tr(const char *text)
{
    return QCoreApplication::translate("Highlighter", text);
}

} // namespace

bool Highlighter::isPattern(const QString &line)
{
    return line.size() > 2 && line.startsWith(u'/') && line.endsWith(u'/');
}

void Highlighter::setWords(const QStringList &lines)
{
    m_words.clear();
    m_errors.clear();
    m_patterns.clear();
    QStringList alternatives;
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        m_words.append(line);
        if (isPattern(line)) {
            const QRegularExpression re(line.mid(1, line.size() - 2), kOptions);
            if (re.isValid())
                m_patterns.append(re);
            else
                m_errors.append(tr("%1: %2").arg(line, re.errorString()));
        } else if (line == QLatin1String("/") || line == QLatin1String("//")) {
            m_errors.append(tr("%1: an empty regular expression").arg(line));
        } else {
            // Several spaces between words match one
            alternatives.append(wildcardPattern(line.simplified()).replace(QStringLiteral("\\ "), QStringLiteral("\\s+")));
        }
    }
    m_wordPattern = alternatives.isEmpty()
                        ? QRegularExpression()
                        : QRegularExpression(kBefore + QStringLiteral("(?:") + alternatives.join(u'|')
                                                 + QStringLiteral(")") + kAfter,
                                             kOptions);
}

void Highlighter::setExceptions(const QStringList &lines)
{
    m_exceptions.clear();
    m_masks.clear();
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        m_exceptions.append(line);
        m_masks.append(IgnoreList::normalizedMask(line.section(u' ', 0, 0)));
    }
}

bool Highlighter::matches(const QString &text) const
{
    if (!m_wordPattern.pattern().isEmpty() && m_wordPattern.match(text).hasMatch())
        return true;
    return std::any_of(m_patterns.cbegin(), m_patterns.cend(),
                       [&text](const QRegularExpression &re) { return re.match(text).hasMatch(); });
}

bool Highlighter::isExempt(const QString &address) const
{
    return std::any_of(m_masks.cbegin(), m_masks.cend(),
                       [&address](const QString &mask) { return IgnoreList::matches(mask, address); });
}
