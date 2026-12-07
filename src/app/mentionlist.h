// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logsearch.h"

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QtQml/qqmlregistration.h>

#include <functional>

class Buffer;
class MessageLog;
Q_MOC_INCLUDE("buffer.h")

// The messages meant for the user, on every network, newest first: those of
// others that mention them, and those of the private conversations
// (Buffer::isForUser). The newest the logs keep, read when they are first
// asked for, then those that come; while the logs are off, those that came
// since adIRC started.
class MentionList : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Use Client.mentions")
    Q_PROPERTY(SearchResultModel *results READ results CONSTANT)
    // Read from the logs; false while they are off
    Q_PROPERTY(bool logged READ isLogged CONSTANT)
    Q_PROPERTY(bool loading READ isLoading NOTIFY loadingChanged)
    // A mention among the lines around it, when its conversation no longer
    // has it: those lines, its row (-1 until they come), and where it was said
    Q_PROPERTY(MessageModel *context READ context CONSTANT)
    Q_PROPERTY(bool contextOpen READ isContextOpen NOTIFY contextChanged)
    Q_PROPERTY(int contextRow READ contextRow NOTIFY contextChanged)
    Q_PROPERTY(QString contextTitle READ contextTitle NOTIFY contextChanged)

public:
    // Read from the logs
    static constexpr int Loaded = 200;
    // Kept as they come: the oldest go beyond
    static constexpr int Kept = 500;

    explicit MentionList(MessageLog *log, QObject *parent = nullptr);

    SearchResultModel *results() const { return m_results; }
    bool isLogged() const { return !m_log.isNull(); }
    bool isLoading() const { return m_loadRequest != 0; }
    MessageModel *context() const { return m_context; }
    bool isContextOpen() const { return m_contextOpen; }
    int contextRow() const { return m_contextRow; }
    QString contextTitle() const { return m_contextTitle; }

    // The display name of a network from its log key
    void setNetworkNamer(std::function<QString(const QString &)> namer) { m_networkNamer = std::move(namer); }
    // The conversation of a network (its log key) that the logs name so
    // (IrcSession::logName), nullptr when it is not open
    void setBufferFinder(std::function<Buffer *(const QString &, const QString &)> finder)
    {
        m_bufferFinder = std::move(finder);
    }

    // Reads the newest from the logs, the first time only
    Q_INVOKABLE void load();
    // A line added to a conversation of a network (its log key): listed when
    // it is meant for the user
    void add(const QString &network, const Buffer *buffer, const MessageLine &line);
    // The message `msgid` of a conversation of a network (its log key)
    // deleted: no longer listed
    void remove(const QString &network, const QString &conversation, const QString &msgid);

    // Shows a mention: in its conversation when it is there (lineRequested),
    // otherwise here, among the lines around it (the context)
    Q_INVOKABLE void show(int row);
    Q_INVOKABLE void closeContext();
    // Opens the conversation of a mention
    Q_INVOKABLE void openConversation(int row);

signals:
    void loadingChanged();
    void contextChanged();
    // The line `sender` said at `time` in a conversation, its raw text
    // `text`, to show there
    void lineRequested(Buffer *buffer, const QDateTime &time, const QString &sender, const QString &text);
    void openRequested(const QString &network, const QString &buffer);

private:
    void onLoaded(int requestId, const QList<LogEntry> &entries);
    void onAroundLoaded(int requestId, const QList<LogEntry> &entries);
    SearchResultModel::Row rowOf(const LogEntry &entry) const;
    // The same line, from the logs or as it came
    static QString keyOf(const LogEntry &entry);

    QPointer<MessageLog> m_log;
    SearchResultModel *m_results;
    MessageModel *m_context;
    std::function<QString(const QString &)> m_networkNamer;
    std::function<Buffer *(const QString &, const QString &)> m_bufferFinder;

    bool m_loaded = false;
    int m_loadRequest = 0;
    QSet<QString> m_keys; // keyOf() the rows

    int m_contextRequest = 0;
    QDateTime m_contextTime;
    QString m_contextSender;
    QString m_contextText;
    bool m_contextOpen = false;
    int m_contextRow = -1;
    QString m_contextTitle;
};
