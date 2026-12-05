// SPDX-License-Identifier: GPL-3.0-or-later
#include "ignorelist.h"

namespace {

struct TypeWord
{
    QLatin1StringView word;
    IgnoreList::Type type;
};

// What /ignore understands; the first word of each type is the one written
const TypeWord typeWords[] = {
    {QLatin1StringView("channel"), IgnoreList::Channel},   {QLatin1StringView("channels"), IgnoreList::Channel},
    {QLatin1StringView("chan"), IgnoreList::Channel},      {QLatin1StringView("private"), IgnoreList::Private},
    {QLatin1StringView("priv"), IgnoreList::Private},      {QLatin1StringView("query"), IgnoreList::Private},
    {QLatin1StringView("notice"), IgnoreList::Notice},     {QLatin1StringView("notices"), IgnoreList::Notice},
    {QLatin1StringView("noti"), IgnoreList::Notice},       {QLatin1StringView("ctcp"), IgnoreList::Ctcp},
    {QLatin1StringView("invite"), IgnoreList::Invite},     {QLatin1StringView("invites"), IgnoreList::Invite},
    {QLatin1StringView("invi"), IgnoreList::Invite},       {QLatin1StringView("dcc"), IgnoreList::Dcc},
    {QLatin1StringView("all"), IgnoreList::All},           {QLatin1StringView("everything"), IgnoreList::All},
};

const IgnoreList::Type orderedTypes[] = {IgnoreList::Channel, IgnoreList::Private, IgnoreList::Notice,
                                         IgnoreList::Ctcp,    IgnoreList::Invite,  IgnoreList::Dcc};

// IRC case folding (RFC 1459): {}|^ are the lower case of []\~
QChar fold(QChar c)
{
    switch (c.unicode()) {
    case u'[':
        return u'{';
    case u']':
        return u'}';
    case u'\\':
        return u'|';
    case u'~':
        return u'^';
    }
    return c.toLower();
}

bool sameMask(const QString &a, const QString &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        if (fold(a.at(i)) != fold(b.at(i)))
            return false;
    }
    return true;
}

} // namespace

QString IgnoreList::normalizedMask(const QString &text)
{
    QString rest = text.trimmed();
    if (rest.isEmpty())
        return {};
    QString nick, user, host;
    const qsizetype at = rest.indexOf(u'@');
    if (at >= 0) {
        host = rest.mid(at + 1);
        rest.truncate(at);
    }
    const qsizetype bang = rest.indexOf(u'!');
    if (bang >= 0) {
        nick = rest.left(bang);
        user = rest.mid(bang + 1);
    } else if (at >= 0) {
        user = rest; // user@host
    } else {
        nick = rest;
    }
    const auto any = [](const QString &part) { return part.isEmpty() ? QStringLiteral("*") : part; };
    return any(nick) + u'!' + any(user) + u'@' + any(host);
}

bool IgnoreList::matches(const QString &mask, const QString &address)
{
    // Back to the last star when the rest does not match
    qsizetype m = 0, a = 0, star = -1, resume = 0;
    while (a < address.size()) {
        if (m < mask.size() && mask.at(m) == u'*') {
            star = m++;
            resume = a;
        } else if (m < mask.size() && (mask.at(m) == u'?' || fold(mask.at(m)) == fold(address.at(a)))) {
            ++m;
            ++a;
        } else if (star >= 0) {
            m = star + 1;
            a = ++resume;
        } else {
            return false;
        }
    }
    while (m < mask.size() && mask.at(m) == u'*')
        ++m;
    return m == mask.size();
}

bool IgnoreList::parse(const QString &line, Entry *entry, QStringList *unknown)
{
    const QStringList words = line.simplified().split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return false;
    entry->mask = normalizedMask(words.first());
    entry->types = {};
    for (qsizetype i = 1; i < words.size(); ++i) {
        const QString word = words.at(i).toLower();
        bool known = false;
        for (const TypeWord &t : typeWords) {
            if (word == t.word) {
                entry->types |= t.type;
                known = true;
                break;
            }
        }
        if (!known && unknown)
            *unknown << words.at(i);
    }
    if (!entry->types)
        entry->types = All;
    return true;
}

QStringList IgnoreList::typeNames()
{
    return {QStringLiteral("channel"), QStringLiteral("private"), QStringLiteral("notice"),
            QStringLiteral("ctcp"),    QStringLiteral("invite"),  QStringLiteral("dcc")};
}

QString IgnoreList::describe(Types types)
{
    if ((types & All) == All || !types)
        return QStringLiteral("everything");
    const QStringList names = typeNames();
    QStringList words;
    for (qsizetype i = 0; i < names.size(); ++i) {
        if (types & orderedTypes[i])
            words << names.at(i);
    }
    return words.join(u' ');
}

IgnoreList IgnoreList::fromLines(const QStringList &lines)
{
    IgnoreList list;
    for (const QString &line : lines) {
        Entry entry;
        if (parse(line, &entry))
            list.add(entry);
    }
    return list;
}

QStringList IgnoreList::toLines() const
{
    QStringList lines;
    for (const Entry &e : m_entries)
        lines << ((e.types & All) == All ? e.mask : e.mask + u' ' + describe(e.types));
    return lines;
}

qsizetype IgnoreList::indexOf(const QString &mask) const
{
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        if (sameMask(m_entries.at(i).mask, mask))
            return i;
    }
    return -1;
}

bool IgnoreList::add(const Entry &entry)
{
    const Entry e{normalizedMask(entry.mask), entry.types ? entry.types : Types(All)};
    if (e.mask.isEmpty())
        return false;
    const qsizetype i = indexOf(e.mask);
    if (i < 0) {
        m_entries << e;
        return true;
    }
    if (m_entries.at(i).types == e.types)
        return false;
    m_entries[i].types = e.types;
    return true;
}

bool IgnoreList::remove(const QString &mask)
{
    const qsizetype i = indexOf(normalizedMask(mask));
    if (i < 0)
        return false;
    m_entries.removeAt(i);
    return true;
}

QStringList IgnoreList::removeMatching(const QString &address)
{
    QStringList removed;
    for (qsizetype i = m_entries.size() - 1; i >= 0; --i) {
        if (matches(m_entries.at(i).mask, address)) {
            removed.prepend(m_entries.at(i).mask);
            m_entries.removeAt(i);
        }
    }
    return removed;
}

bool IgnoreList::ignores(const QString &address, Type type) const
{
    for (const Entry &e : m_entries) {
        if ((e.types & type) && matches(e.mask, address))
            return true;
    }
    return false;
}

QStringList IgnoreList::matching(const QString &address) const
{
    QStringList masks;
    for (const Entry &e : m_entries) {
        if (matches(e.mask, address))
            masks << e.mask;
    }
    return masks;
}
