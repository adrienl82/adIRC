// SPDX-License-Identifier: GPL-3.0-or-later
#include "whois.h"

#include "ircformatter.h"
#include "ircmessage.h"

namespace {

bool isNumber(const QString &s)
{
    if (s.isEmpty())
        return false;
    for (const QChar c : s) {
        if (c < u'0' || c > u'9')
            return false;
    }
    return true;
}

// The text of a reply without what it starts with ("is connecting from ")
QString without(const QString &text, QLatin1String start)
{
    return text.startsWith(start, Qt::CaseInsensitive) ? text.mid(start.size()).trimmed() : text;
}

} // namespace

bool WhoisReply::add(const IrcMessage &m)
{
    if (!m.isNumeric() || m.params.size() < 2)
        return false;
    const int code = m.command.toInt();
    // <me> <nick> ... :<text>
    const QString text = m.params.size() > 2 ? m.params.last() : QString();
    if (nick.isEmpty() || code == 311)
        nick = m.param(1);

    switch (code) {
    case 311: // user host * :real name
        user = m.param(2);
        host = m.param(3);
        realName = IrcFormatter::strip(m.param(5));
        return true;
    case 312: // server :server info
        server = m.param(2);
        serverInfo = m.param(3);
        return true;
    case 313:
        operatorText = text;
        return true;
    case 317: { // idle seconds, signon time (not on every server) :text
        idle = isNumber(m.param(2)) ? m.param(2).toLongLong() : -1;
        if (m.params.size() > 4 && isNumber(m.param(3)))
            signon = m.param(3).toLongLong();
        return true;
    }
    case 319: // :channels, maybe on several lines
        channels += text.split(u' ', Qt::SkipEmptyParts);
        return true;
    case 330: // account :is logged in as
        account = m.param(2);
        return true;
    case 301:
        away = IrcFormatter::strip(text);
        return true;
    case 671:
        secure = true;
        return true;
    case 276: // :has client certificate fingerprint <fingerprint>
        fingerprint = text.section(u' ', -1);
        return true;
    case 338: // [user@host] address :actually using host, or :is actually user@host [address]
        actualHost = m.params.size() > 3 ? m.params.mid(2, m.params.size() - 3).join(u' ')
                                         : without(text, QLatin1String("is actually "));
        return true;
    case 378: // :is connecting from *@host address
        actualHost = without(text, QLatin1String("is connecting from "));
        return true;
    case 379: // :is using modes +iw
        modes = without(text, QLatin1String("is using modes "));
        return true;
    case 335: // :is a bot
        bot = true;
        return true;
    case 307: // :has identified for this nick
        registered = true;
        return true;
    case 401: // no such nick
    case 402: // no such server
        found = false;
        error = text;
        return true;
    default:
        break;
    }
    // Something else the server tells about them (320...)
    if (code >= 300 && code < 400 && code != 318) {
        other << IrcFormatter::strip(m.params.mid(2).join(u' '));
        return true;
    }
    return false;
}

qsizetype WhoisReply::channelStart(const QString &entry, QStringView prefixes, QStringView types)
{
    qsizetype i = 0;
    while (i < entry.size() - 1 && !types.contains(entry.at(i)) && prefixes.contains(entry.at(i)))
        ++i;
    return i;
}

QVariantMap WhoisReply::toMap() const
{
    return {
        {QStringLiteral("nick"), nick},
        {QStringLiteral("found"), found},
        {QStringLiteral("error"), error},
        {QStringLiteral("user"), user},
        {QStringLiteral("host"), host},
        {QStringLiteral("realName"), realName},
        {QStringLiteral("server"), server},
        {QStringLiteral("serverInfo"), serverInfo},
        {QStringLiteral("account"), account},
        {QStringLiteral("channels"), channels},
        {QStringLiteral("idle"), idle},
        {QStringLiteral("signon"), signon},
        {QStringLiteral("away"), away},
        {QStringLiteral("secure"), secure},
        {QStringLiteral("fingerprint"), fingerprint},
        {QStringLiteral("actualHost"), actualHost},
        {QStringLiteral("operatorText"), operatorText},
        {QStringLiteral("modes"), modes},
        {QStringLiteral("bot"), bot},
        {QStringLiteral("registered"), registered},
        {QStringLiteral("other"), other},
    };
}
