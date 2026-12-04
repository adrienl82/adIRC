// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QMap>
#include <QString>
#include <QStringList>

// A single IRC protocol message, with IRCv3 message tags.
// https://modern.ircdocs.horse/#message-format
class IrcMessage
{
public:
    QMap<QString, QString> tags;
    QString source;   // "nick!user@host" or server name
    QString command;  // always upper case
    QStringList params;

    static IrcMessage parse(const QByteArray &line);
    static IrcMessage make(const QString &command, const QStringList &params = {});

    // Serialized line, terminated by CRLF. CR/LF inside parameters are stripped.
    QByteArray serialize() const;

    bool isValid() const { return !command.isEmpty(); }
    bool isNumeric() const;
    QString param(int index) const { return params.value(index); }

    QString nick() const;
    QString ident() const;
    QString host() const;

    // Value of the IRCv3 "time" tag (server-time), or the current time.
    QDateTime time() const;

    static QString escapeTagValue(const QString &value);
    static QString unescapeTagValue(const QString &value);
};
