// SPDX-License-Identifier: GPL-3.0-or-later
#include "netsplit.h"

namespace {

bool isAsciiLetter(QChar c)
{
    return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z');
}

// Labels of letters, digits, '-', '_' or '*' (a hidden part) between
// dots, two at least, the last one of two letters or more: "irc.example.net",
// "*.net", "*.split"
bool isServerName(QStringView name)
{
    if (name.isEmpty() || name.startsWith(u'.') || name.endsWith(u'.') || name.contains(u".."))
        return false;
    for (const QChar c : name) {
        const bool digit = c >= u'0' && c <= u'9';
        if (!isAsciiLetter(c) && !digit && c != u'.' && c != u'-' && c != u'_' && c != u'*')
            return false;
    }
    const qsizetype dot = name.lastIndexOf(u'.');
    if (dot < 0)
        return false;
    const QStringView top = name.mid(dot + 1);
    if (top.size() < 2)
        return false;
    for (const QChar c : top) {
        if (!isAsciiLetter(c))
            return false;
    }
    return true;
}

} // namespace

Netsplit Netsplit::fromQuitReason(const QString &reason)
{
    // The two names, a single space between them
    const qsizetype space = reason.indexOf(u' ');
    if (space <= 0 || reason.indexOf(u' ', space + 1) >= 0)
        return {};
    const QStringView first = QStringView(reason).left(space);
    const QStringView second = QStringView(reason).mid(space + 1);
    if (!isServerName(first) || !isServerName(second) || first.compare(second, Qt::CaseInsensitive) == 0)
        return {};
    return {first.toString(), second.toString()};
}
