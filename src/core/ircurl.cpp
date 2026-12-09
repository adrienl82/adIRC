// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircurl.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

bool IrcUrl::isIrcUrl(QStringView text)
{
    const QStringView t = text.trimmed();
    return t.startsWith(u"irc://", Qt::CaseInsensitive) || t.startsWith(u"ircs://", Qt::CaseInsensitive);
}

IrcUrl IrcUrl::parse(const QString &text)
{
    IrcUrl result;
    if (!isIrcUrl(text))
        return result;
    const QUrl url(text.trimmed(), QUrl::TolerantMode);
    if (!url.isValid() || url.host().isEmpty())
        return result;
    result.tls = url.scheme().compare(u"ircs", Qt::CaseInsensitive) == 0;
    result.host = url.host().toLower();
    result.port = url.port(result.tls ? 6697 : 6667);

    // The target: the path, or the fragment of irc://host/#channel
    QString entity = url.path(QUrl::FullyDecoded);
    if (entity.startsWith(u'/'))
        entity.remove(0, 1);
    if (entity.isEmpty() && url.hasFragment())
        entity = u'#' + url.fragment(QUrl::FullyDecoded);
    QStringList parts = entity.split(u',');
    QString target = parts.takeFirst().trimmed();
    bool server = false;
    for (const QString &flag : std::as_const(parts)) {
        const QString f = flag.trimmed().toLower();
        if (f == u"isuser" || f == u"isnick")
            result.user = true;
        else if (f == u"isnetwork")
            result.network = true;
        else if (f == u"isserver")
            server = true;
    }
    if (result.user) {
        // nick[!user][@host]: the nick
        const qsizetype end = target.indexOf(QRegularExpression(QStringLiteral("[!@]")));
        if (end >= 0)
            target.truncate(end);
    }
    // No space, comma or control in a channel or nick
    if (target.contains(QRegularExpression(QStringLiteral("[\\s,\\x00-\\x1f]"))))
        target.clear();
    result.target = target;
    if (!result.user && !target.isEmpty())
        result.key = QUrlQuery(url).queryItemValue(QStringLiteral("key"), QUrl::FullyDecoded);
    if (!server && !result.host.contains(u'.') && QHostAddress(result.host).isNull())
        result.network = true;
    return result;
}

QString IrcUrl::channel(QStringView chanTypes) const
{
    if (target.isEmpty() || user)
        return {};
    if (chanTypes.isEmpty())
        chanTypes = u"#";
    return chanTypes.contains(target.at(0)) ? target : chanTypes.at(0) + target;
}

static QString domainOf(const QString &host)
{
    if (!QHostAddress(host).isNull())
        return {};
    const QStringList labels = host.toLower().split(u'.', Qt::SkipEmptyParts);
    if (labels.size() < 2)
        return {};
    return labels.at(labels.size() - 2) + u'.' + labels.last();
}

int IrcUrl::match(const QString &serverHost, const QString &networkName, const IrcUrl &url)
{
    if (!url.isValid())
        return 0;
    if (serverHost.compare(url.host, Qt::CaseInsensitive) == 0)
        return 3;
    if (!networkName.isEmpty() && networkName.compare(url.host, Qt::CaseInsensitive) == 0)
        return 2;
    const QString domain = domainOf(url.host);
    if (!url.network && !domain.isEmpty() && domain == domainOf(serverHost))
        return 1;
    return 0;
}
