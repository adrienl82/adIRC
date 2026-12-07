// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "messagemodel.h"

#include <QMetaObject>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

// A scrollback as shown: the arrivals, departures and nick changes of
// others can be left out, all of them or those of people who had not spoken
// lately (MessageLine::quiet). The user's own are always shown.
class MessageFilter : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(MessageModel *messages READ messages WRITE setMessages NOTIFY messagesChanged)
    Q_PROPERTY(Events events READ events WRITE setEvents NOTIFY eventsChanged)
    // MessageModel::markerRow as a row of this model (-1: no marker)
    Q_PROPERTY(int markerRow READ markerRow NOTIFY markerChanged)

public:
    enum Events {
        AllEvents,    // all of them
        ActiveEvents, // those of people who spoke lately
        NoEvents,     // none
    };
    Q_ENUM(Events)

    explicit MessageFilter(QObject *parent = nullptr);

    MessageModel *messages() const { return m_messages; }
    void setMessages(MessageModel *messages);
    Events events() const { return m_events; }
    void setEvents(Events events);
    int markerRow() const;
    // The row of the message with this id (IRCv3 msgid), -1 if it is not
    // shown
    Q_INVOKABLE int rowOf(const QString &msgid) const;
    // The row of the message, action or notice `sender` said at `time`, its
    // raw text `text`, -1 if it is not shown
    Q_INVOKABLE int rowOfLine(const QDateTime &time, const QString &sender, const QString &text) const;

    // Whether a line is shown
    static bool shows(Events events, int kind, bool self, bool quiet);

signals:
    void messagesChanged();
    void eventsChanged();
    void markerChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QPointer<MessageModel> m_messages;
    QMetaObject::Connection m_markerConnection;
    Events m_events = AllEvents;
};
