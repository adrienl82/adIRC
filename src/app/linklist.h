// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "loglinelist.h"

#include <QSet>

// The links posted in a conversation, newest first: those of the newest
// lines its logs keep and of the lines it has, then those that come. Each
// link of a message is a row of its own (SearchResultModel::Row::link), the
// same link said again too. Read again for each conversation given; a
// filter keeps the links, senders or messages that hold a text.
class LinkList : public LogLineList
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Use Client.links")
    Q_PROPERTY(Buffer *buffer READ buffer WRITE setBuffer NOTIFY bufferChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    // The links found, whatever the filter
    Q_PROPERTY(int total READ total NOTIFY totalChanged)

public:
    // The lines with links read from the logs
    static constexpr int Loaded = 500;
    // The links kept: the oldest go beyond
    static constexpr int Kept = 1000;

    explicit LinkList(MessageLog *log, QObject *parent = nullptr);

    Buffer *buffer() const { return m_buffer; }
    // Its links listed: those it has at once, those of its logs once read
    void setBuffer(Buffer *buffer);
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    int total() const { return int(m_all.size()); }

    // A line added to a conversation: its links listed, when it is this one
    void add(const Buffer *buffer, const MessageLine &line);
    // The message `msgid` of a conversation of a network (its log key)
    // deleted: its links no longer listed
    void remove(const QString &network, const QString &conversation, const QString &msgid);

signals:
    void bufferChanged();
    void filterChanged();
    void totalChanged();

private:
    void onLoaded(int requestId, const QList<LogEntry> &entries);
    // The line as the logs keep it
    LogEntry entryOf(const MessageLine &line) const;
    // The rows of its links: none for a line that is not said, or deleted
    QList<SearchResultModel::Row> rowsOf(const LogEntry &entry) const;
    bool matches(const SearchResultModel::Row &row) const;
    // The rows the filter keeps, shown
    void showRows();
    void clear();

    QPointer<Buffer> m_buffer;
    QString m_network;      // the log key of its session
    QString m_conversation; // its name in the logs
    QString m_filter;
    QList<SearchResultModel::Row> m_all; // newest first
    QSet<QString> m_keys;                // keyOf() the lines listed
};
