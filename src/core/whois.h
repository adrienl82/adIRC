// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QStringList>
#include <QVariantMap>

class IrcMessage;

// What a WHOIS tells about someone, gathered from the replies that come
// before the end (318): who they are (311), where (312, 319), how long idle
// (317), their account (330), away message (301), secure connection (671)...
// https://modern.ircdocs.horse/#whois-message
struct WhoisReply
{
    QString nick;      // as the server writes it
    bool found = true; // false: no such nick (401)
    QString error;
    QString user;
    QString host;
    QString realName;
    QString server;
    QString serverInfo;
    QString account;
    QStringList channels; // with their prefix: "@#chan"
    qint64 idle = -1;     // seconds
    qint64 signon = 0;    // seconds since 1970, 0 when not known
    QString away;
    bool secure = false;
    QString fingerprint;  // of the client certificate
    QString actualHost;   // the real host or address (338, 378)
    QString operatorText; // "is an IRC operator", as the server says it
    QString modes;
    bool bot = false;
    bool registered = false; // the nick is registered (307)
    QStringList other;       // the other lines, as the server words them

    // Adds a reply about this nick (a numeric, not the end); false when it
    // is none
    bool add(const IrcMessage &m);
    // For QML
    QVariantMap toMap() const;

    // Where the name starts in a channel of the list: after the prefixes of
    // their status there ("@" in "@#chan"), given those of the server and
    // its channel types (ISUPPORT PREFIX, CHANTYPES)
    static qsizetype channelStart(const QString &entry, QStringView prefixes, QStringView types);
};
