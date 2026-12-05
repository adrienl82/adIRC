// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logstore.h"

#include <QDateTime>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

// Reads one of HexChat's text logs (logs/<network>/<channel or nick>.log),
// line by line. It understands the English and French texts of HexChat's
// events and its "Mon dd hh:mm:ss" time stamps (English or French month
// names); the year comes from the "**** BEGIN LOGGING AT <date>" lines.
//
// Kept: messages, actions, notices, joins, parts, quits, nick changes,
// kicks, modes and topic changes, in adIRC's words. Left out: the lines
// HexChat writes for itself (whois replies, "Now talking on" aside, topic on
// join, CTCP, server errors...), what the user sent to someone else, notices
// from services and servers, and the user's identification messages.
class HexChatLogParser
{
public:
    struct Line
    {
        QDateTime time;
        int kind = LogKind::Message;
        QString sender;
        QString text;
        bool self = false;
        bool highlight = false;
    };

    // `buffer`: the channel or nick of the file; `ownNicks`: the user's nicks
    HexChatLogParser(const QString &buffer, const QStringList &ownNicks);

    // First pass: who appears in the file. HexChat writes actions and its
    // own messages the same way ("*<tab>text"): a line it did not write for
    // an event is an action only when its first word is someone seen here.
    void learn(const QString &line);

    // Second pass, from the start of the file again: returns true and fills
    // `out` when the line is kept
    bool parse(const QString &line, Line &out);

    // Before the second pass
    void rewind();

private:
    enum class Body { Skip, Kept, Unknown };
    Body parseBody(QStringView body, Line &out, QStringList *nicks);
    Body parseEvent(const QString &event, Line &out, QStringList *nicks);
    bool readTime(const QString &line, qsizetype &bodyStart);
    bool isOwn(const QString &nick) const;
    bool mentionsMe(const QString &text) const;

    QString m_buffer;
    bool m_channel = false;
    QStringList m_ownNicks;
    QString m_currentNick; // after a "You are now known as"
    QSet<QString> m_known; // lower case
    QRegularExpression m_mention;

    // Time
    int m_year = 0;
    int m_month = 0;
    QDateTime m_last;
};

struct HexChatImportOptions
{
    QString folder;                      // HexChat's configuration folder (with logs/)
    QHash<QString, QString> networkKeys; // adIRC server host (lower case) -> its log key
    QStringList ownNicks;                // in addition to HexChat's
};

struct HexChatImportResult
{
    bool ok = false;
    QString error;
    int files = 0;            // conversation logs read
    qint64 imported = 0;      // lines written
    qint64 alreadyImported = 0;
    qint64 overlapping = 0;   // not older than what adIRC logged itself
    QStringList networks;     // "Libera.net -> irc.libera.chat"
};

// Imports HexChat's channel and private conversation logs into a LogStore
// (origin LogOrigin::HexChat). Server tabs and services are left out.
//
// Lines are imported only when they are older than the first line adIRC
// logged itself in the same buffer, so the history does not repeat when
// both clients were running. The import can be run again: what was already
// imported is skipped (progress is kept in the store's meta values), and
// LogStore::removeOrigin(LogOrigin::HexChat, HexChatImport::metaPrefix())
// takes it all back out.
class HexChatImport
{
public:
    // The folder HexChat uses on this system, empty when there is none
    static QString defaultFolder();
    static QString metaPrefix() { return QStringLiteral("import.hexchat:"); }

    // `file`: the log being read (network/name.log), `done` of `total` files
    using Progress = std::function<void(const QString &file, int done, int total)>;

    static HexChatImportResult run(LogStore &store, const HexChatImportOptions &options,
                                   const Progress &progress = {});
};
