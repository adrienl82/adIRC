// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "textencoding.h"

#include <QByteArray>
#include <QDateTime>
#include <QMap>
#include <QString>
#include <QStringList>

// A single IRC protocol message, with IRCv3 message tags.
// https://modern.ircdocs.horse/#message-format
//
// The tags are UTF-8, as IRCv3 has them; the rest of the line is in the
// network's encoding (see TextEncoding). A tag value that is not valid
// UTF-8 is dropped, as the message-tags specification allows, rather than
// read with replacement characters.
class IrcMessage
{
public:
    QMap<QString, QString> tags;
    QString source;   // "nick!user@host" or server name
    QString command;  // always upper case
    QStringList params;

    static IrcMessage parse(const QByteArray &line, const TextEncoding &encoding = {});
    static IrcMessage make(const QString &command, const QStringList &params = {});

    // Serialized line, terminated by CRLF. CR/LF inside parameters are
    // stripped. `lossy`, if given, tells whether a character had no byte in
    // the encoding, and went as "?".
    QByteArray serialize(const TextEncoding &encoding = {}, bool *lossy = nullptr) const;
    // A line as it is (/quote), without CRLF: its tags in UTF-8, the rest
    // in the encoding
    static QByteArray encodeLine(QStringView line, const TextEncoding &encoding, bool *lossy = nullptr);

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
