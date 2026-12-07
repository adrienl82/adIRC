// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "loglinelist.h"

#include <QSet>

// The messages meant for the user, on every network, newest first: those of
// others that mention them, and those of the private conversations
// (Buffer::isForUser). The newest the logs keep, read when they are first
// asked for, then those that come; while the logs are off, those that came
// since adIRC started.
class MentionList : public LogLineList
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Use Client.mentions")

public:
    // Read from the logs
    static constexpr int Loaded = 200;
    // Kept as they come: the oldest go beyond
    static constexpr int Kept = 500;

    explicit MentionList(MessageLog *log, QObject *parent = nullptr);

    // Reads the newest from the logs, the first time only
    Q_INVOKABLE void load();
    // A line added to a conversation of a network (its log key): listed when
    // it is meant for the user
    void add(const QString &network, const Buffer *buffer, const MessageLine &line);
    // The message `msgid` of a conversation of a network (its log key)
    // deleted: no longer listed
    void remove(const QString &network, const QString &conversation, const QString &msgid);

private:
    void onLoaded(int requestId, const QList<LogEntry> &entries);

    bool m_loaded = false;
    QSet<QString> m_keys; // keyOf() the rows
};
