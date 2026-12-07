// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logstore.h"
#include "messagemodel.h"

#include <QAbstractListModel>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <functional>

class MessageLog;

// Search results, most recent first
class SearchResultModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by LogSearch")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        TimeRole = Qt::UserRole + 1,
        TimeTextRole,
        NetworkRole,
        BufferRole,
        KindRole,
        SenderRole,
        SenderColorRole,
        HtmlRole,
        SelfRole,
        LinkRole,
    };

    struct Row
    {
        LogEntry entry;
        QString networkLabel;
        QString bufferLabel;
        QString marked; // the text, LogStore's markers around the matches
        QString link;   // the address the row is for (LinkList)
    };

    explicit SearchResultModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_rows.size()); }
    const Row *rowAt(int row) const;
    void setRows(QList<Row> rows);
    void clear() { setRows({}); }
    // A row put at `row`
    void insert(int row, const Row &r);
    // Only the first `count` rows stay
    void truncate(int count);
    // The row `row` taken away
    void remove(int row);
    // The colors of the theme changed
    void refreshHtml();

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

// Full-text search in the logs, for the search panel
class LogSearch : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Use Client.logSearch")
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(Scope scope READ scope WRITE setScope NOTIFY scopeChanged)
    Q_PROPERTY(bool available READ isAvailable CONSTANT)
    Q_PROPERTY(bool fullText READ hasFullText NOTIFY fullTextChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(bool searched READ hasSearched NOTIFY busyChanged)
    Q_PROPERTY(QString bufferLabel READ bufferLabel NOTIFY targetChanged)
    Q_PROPERTY(QString networkLabel READ networkLabel NOTIFY targetChanged)
    Q_PROPERTY(SearchResultModel *results READ results CONSTANT)
    Q_PROPERTY(MessageModel *context READ context CONSTANT)
    Q_PROPERTY(bool contextOpen READ isContextOpen NOTIFY contextChanged)
    Q_PROPERTY(int contextRow READ contextRow NOTIFY contextChanged)
    Q_PROPERTY(QString contextTitle READ contextTitle NOTIFY contextChanged)

public:
    enum Scope { ThisBuffer, ThisNetwork, AllNetworks };
    Q_ENUM(Scope)

    // Lines shown before and after a result
    static constexpr int ContextLines = 30;

    explicit LogSearch(MessageLog *log, QObject *parent = nullptr);

    QString text() const { return m_text; }
    void setText(const QString &text);
    Scope scope() const { return m_scope; }
    void setScope(Scope scope);

    bool isAvailable() const { return !m_log.isNull(); }
    bool hasFullText() const;
    bool isBusy() const { return m_pending != 0; }
    bool hasSearched() const { return m_searched; }
    QString bufferLabel() const { return m_bufferLabel; }
    QString networkLabel() const { return m_networkLabel; }

    SearchResultModel *results() const { return m_results; }
    MessageModel *context() const { return m_context; }
    bool isContextOpen() const { return m_contextOpen; }
    int contextRow() const { return m_contextRow; }
    QString contextTitle() const { return m_contextTitle; }

    // The current buffer, for the "this buffer" and "this network" scopes
    void setTarget(const QString &network, const QString &buffer, const QString &bufferLabel,
                   const QString &networkLabel);
    // Display name of a network from its log key
    void setNetworkNamer(std::function<QString(const QString &)> namer) { m_networkNamer = std::move(namer); }

    // A line of the logs as the context shows it
    static MessageLine contextLine(const LogEntry &entry);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void showContext(int row);
    Q_INVOKABLE void closeContext();
    Q_INVOKABLE void openResult(int row);

signals:
    void textChanged();
    void scopeChanged();
    void fullTextChanged();
    void busyChanged();
    void targetChanged();
    void contextChanged();
    void openRequested(const QString &network, const QString &buffer);

private:
    void onSearchFinished(int requestId, const QList<LogHit> &hits);
    void onAroundLoaded(int requestId, const QList<LogEntry> &entries);
    void setPending(int requestId);
    QString networkName(const QString &key) const;

    QPointer<MessageLog> m_log;
    SearchResultModel *m_results;
    MessageModel *m_context;
    QTimer m_debounce;
    std::function<QString(const QString &)> m_networkNamer;

    QString m_text;
    Scope m_scope = ThisBuffer;
    QString m_network;
    QString m_buffer;
    QString m_bufferLabel;
    QString m_networkLabel;
    int m_pending = 0;
    bool m_searched = false;

    int m_contextRequest = 0;
    qint64 m_contextEntry = 0;
    bool m_contextOpen = false;
    int m_contextRow = -1;
    QString m_contextTitle;
};
