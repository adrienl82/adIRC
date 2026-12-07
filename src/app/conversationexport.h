// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logexport.h"
#include "logstore.h"

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>

class MessageLog;

// A conversation of the logs written to a file (Client.exporter): which one,
// over which period, as text or as a web page, with the arrivals and
// departures or not, and how many lines that makes. The format, the
// arrivals and the folder last used are kept in adIRC.ini ([export]).
class ConversationExport : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Client.exporter")
    // There are logs (they may be turned off)
    Q_PROPERTY(bool available READ isAvailable CONSTANT)
    // The conversations of the logs, by network then name: {network,
    // networkName, buffer, label, lines, first, last}
    Q_PROPERTY(QVariantList conversations READ conversations NOTIFY conversationsChanged)
    Q_PROPERTY(bool loading READ isLoading NOTIFY conversationsChanged)
    // The one chosen: its index in conversations, -1 for none
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY selectionChanged)
    Q_PROPERTY(Period period READ period WRITE setPeriod NOTIFY selectionChanged)
    // The days chosen (Dates), as 2026-12-07; empty: no bound
    Q_PROPERTY(QString from READ from WRITE setFrom NOTIFY selectionChanged)
    Q_PROPERTY(QString to READ to WRITE setTo NOTIFY selectionChanged)
    Q_PROPERTY(bool datesValid READ datesValid NOTIFY selectionChanged)
    Q_PROPERTY(Format format READ format WRITE setFormat NOTIFY optionsChanged)
    // The arrivals, departures and nick changes
    Q_PROPERTY(bool arrivals READ arrivals WRITE setArrivals NOTIFY optionsChanged)
    // The lines that would be written, and when they start and end, once
    // counted
    Q_PROPERTY(qint64 lines READ lines NOTIFY countChanged)
    Q_PROPERTY(bool counted READ isCounted NOTIFY countChanged)
    Q_PROPERTY(QDateTime first READ first NOTIFY countChanged)
    Q_PROPERTY(QDateTime last READ last NOTIFY countChanged)
    // A file being written
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    // The file proposed: in the folder last used, named after the
    // conversation and its days
    Q_PROPERTY(QUrl suggestedFile READ suggestedFile NOTIFY suggestionChanged)
    Q_PROPERTY(QUrl folder READ folder NOTIFY suggestionChanged)

public:
    enum Period { Everything, Today, Week, Month, Dates };
    Q_ENUM(Period)
    enum Format { Text = LogExport::Text, Html = LogExport::Html };
    Q_ENUM(Format)

    ConversationExport(MessageLog *log, const QString &settingsFile, QObject *parent = nullptr);

    bool isAvailable() const { return !m_log.isNull(); }
    QVariantList conversations() const;
    bool isLoading() const { return m_conversationsRequest != 0; }
    int current() const { return m_current; }
    void setCurrent(int index);
    Period period() const { return m_period; }
    void setPeriod(Period period);
    QString from() const { return m_from; }
    void setFrom(const QString &day);
    QString to() const { return m_to; }
    void setTo(const QString &day);
    bool datesValid() const;
    Format format() const { return m_format; }
    void setFormat(Format format);
    bool arrivals() const { return m_arrivals; }
    void setArrivals(bool arrivals);
    qint64 lines() const { return m_span.lines; }
    bool isCounted() const { return m_counted; }
    QDateTime first() const { return m_span.first; }
    QDateTime last() const { return m_span.last; }
    bool isBusy() const { return m_exportRequest != 0; }
    QUrl suggestedFile() const;
    QUrl folder() const;

    // The display name of a network from its log key (empty: the key)
    void setNetworkNamer(std::function<QString(const QString &)> namer) { m_networkNamer = std::move(namer); }

    // The range of the choices
    LogRange range() const;

    // The conversations read again, this one chosen when it is there (none
    // given: the one chosen before)
    Q_INVOKABLE void load(const QString &network = {}, const QString &buffer = {});
    // The file written, the times as the conversations show them
    // (QDateTime::toString, "HH:mm" when empty), the extension of the format
    // added to a name without one; finished() tells how it went
    Q_INVOKABLE void exportTo(const QUrl &file, const QString &timeFormat = {});
    // The file selected in the file manager
    Q_INVOKABLE void showInFolder(const QString &path) const;
    // The day of a time as the files write it, in the language of the
    // interface: "December 7, 2026"
    Q_INVOKABLE QString dateText(const QDateTime &time) const;

signals:
    void conversationsChanged();
    void selectionChanged();
    void optionsChanged();
    void countChanged();
    void busyChanged();
    void suggestionChanged();
    // A file written (`ok`), with `lines` lines, or why not; `path` with
    // the separators of the system
    void finished(bool ok, qint64 lines, const QString &path, const QString &error);

private:
    void onConversationsLoaded(int requestId, const QList<LogConversation> &conversations);
    void onSpanLoaded(int requestId, const LogSpan &span);
    void onExportFinished(int requestId, qint64 lines, const QString &error);
    // The lines counted again, a moment after the last change
    void recount();
    void count();
    QString networkName(const QString &key) const;
    void save(const char *key, const QVariant &value) const;

    QPointer<MessageLog> m_log;
    QString m_settingsFile;
    std::function<QString(const QString &)> m_networkNamer;
    QList<LogConversation> m_conversations;
    int m_current = -1;
    // The one to choose once the conversations are read
    QString m_wantedNetwork;
    QString m_wantedBuffer;
    Period m_period = Everything;
    QString m_from;
    QString m_to;
    Format m_format = Text;
    bool m_arrivals = true;
    QString m_folder;
    LogSpan m_span;
    bool m_counted = false;
    QTimer m_countTimer;
    int m_conversationsRequest = 0;
    int m_spanRequest = 0;
    int m_exportRequest = 0;
    QString m_exportPath;
};
