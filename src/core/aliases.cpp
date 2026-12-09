// SPDX-License-Identifier: GPL-3.0-or-later
#include "aliases.h"

#include <QRegularExpression>
#include <QSettings>

bool Aliases::isValidName(const QString &name)
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_-]{1,32}$"));
    return valid.match(name).hasMatch();
}

std::optional<QString> Aliases::expansionOf(const QString &name) const
{
    for (const Alias &a : m_aliases) {
        if (a.name.compare(name, Qt::CaseInsensitive) == 0)
            return a.expansion;
    }
    return std::nullopt;
}

bool Aliases::set(const QString &name, const QString &expansion)
{
    const QString value = expansion.trimmed();
    if (!isValidName(name) || value.isEmpty() || value.contains(u'\n'))
        return false;
    for (Alias &a : m_aliases) {
        if (a.name.compare(name, Qt::CaseInsensitive) == 0) {
            if (a.expansion != value) {
                a.expansion = value;
                emit changed();
            }
            return true;
        }
    }
    m_aliases.append({name.toLower(), value});
    emit changed();
    return true;
}

bool Aliases::remove(const QString &name)
{
    const qsizetype removed = m_aliases.removeIf([&](const Alias &a) { return a.name.compare(name, Qt::CaseInsensitive) == 0; });
    if (removed)
        emit changed();
    return removed > 0;
}

QStringList Aliases::expand(const QString &expansion, const QString &args, const QString &me, const QString &chan,
                            int *missing)
{
    if (missing)
        *missing = 0;
    const QStringList words = args.split(u' ', Qt::SkipEmptyParts);
    // $1..$9, $1-..$9-, $me, $chan, $$ for a $
    static const QRegularExpression token(QStringLiteral("\\$(?:([1-9])(-?)|(me|chan)\\b|(\\$))"));
    QStringList lines;
    for (const QString &part : expansion.split(QStringLiteral(" | "), Qt::SkipEmptyParts)) {
        QString out;
        qsizetype last = 0;
        auto it = token.globalMatch(part);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            out += part.mid(last, m.capturedStart() - last);
            last = m.capturedEnd();
            if (m.capturedLength(1)) {
                const int n = m.captured(1).toInt();
                if (n > words.size()) {
                    if (missing)
                        *missing = n;
                    return {};
                }
                out += m.capturedLength(2) ? words.mid(n - 1).join(u' ') : words.at(n - 1);
            } else if (m.captured(3) == QLatin1String("me")) {
                out += me;
            } else if (m.captured(3) == QLatin1String("chan")) {
                out += chan;
            } else {
                out += u'$';
            }
        }
        out += part.mid(last);
        out = out.trimmed();
        if (out.isEmpty())
            continue;
        lines << (out.startsWith(u'/') ? out : u'/' + out);
    }
    return lines;
}

QString Aliases::text() const
{
    QStringList lines;
    for (const Alias &a : m_aliases)
        lines << a.name + QStringLiteral(" = ") + a.expansion;
    return lines.join(u'\n');
}

QStringList Aliases::setText(const QString &text)
{
    QList<Alias> read;
    QStringList refused;
    for (const QString &raw : text.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        QString name = line.section(u'=', 0, 0).trimmed();
        if (name.startsWith(u'/'))
            name.remove(0, 1);
        const QString expansion = line.section(u'=', 1).trimmed();
        if (!line.contains(u'=') || !isValidName(name) || expansion.isEmpty()) {
            refused << line;
            continue;
        }
        read.removeIf([&](const Alias &a) { return a.name.compare(name, Qt::CaseInsensitive) == 0; });
        read.append({name.toLower(), expansion});
    }
    const bool same = read.size() == m_aliases.size()
                      && std::equal(read.cbegin(), read.cend(), m_aliases.cbegin(), [](const Alias &a, const Alias &b) {
                             return a.name == b.name && a.expansion == b.expansion;
                         });
    if (!same) {
        m_aliases = read;
        emit changed();
    }
    return refused;
}

void Aliases::load(QSettings &settings)
{
    m_aliases.clear();
    settings.beginGroup(QStringLiteral("aliases"));
    for (const QString &name : settings.childKeys()) {
        const QString expansion = settings.value(name).toString().trimmed();
        if (isValidName(name) && !expansion.isEmpty())
            m_aliases.append({name.toLower(), expansion});
    }
    settings.endGroup();
}

void Aliases::save(QSettings &settings) const
{
    settings.remove(QStringLiteral("aliases"));
    if (m_aliases.isEmpty())
        return;
    settings.beginGroup(QStringLiteral("aliases"));
    for (const Alias &a : m_aliases)
        settings.setValue(a.name, a.expansion);
    settings.endGroup();
}
