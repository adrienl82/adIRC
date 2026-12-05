// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QtQml/qqmlregistration.h>

struct MessageLine
{
    QDateTime time;
    int kind = 0; // MessageModel::Kind
    QString sender;
    QString text; // raw text, with IRC formatting codes
    QString html; // computed on append
    bool highlight = false;
    bool self = false;
    bool persist = true; // written to the log database
};

// The scrollback of one buffer. A Separator line is inserted before the
// first line of each day.
class MessageModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Messages belong to a Buffer")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    // Stored in the log database: append new kinds at the end only
    enum Kind { Message, Action, Notice, Join, Part, Quit, Nick, Kick, Mode, Topic, Info, Error, Motd, Separator };
    Q_ENUM(Kind)

    enum Roles {
        TimeRole = Qt::UserRole + 1,
        TimeTextRole,
        KindRole,
        SenderRole,
        SenderColorRole,
        TextRole,
        HtmlRole,
        HighlightRole,
        SelfRole,
    };

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_lines.size()); }
    void append(MessageLine line);

    // Older lines (oldest first) loaded from the logs, inserted at the top
    void prependHistory(QList<MessageLine> lines);

    Q_INVOKABLE void clear();

signals:
    void countChanged();

private:
    static MessageLine separator(const QDateTime &time);
    static void prepare(MessageLine &line);

    QList<MessageLine> m_lines;
    int m_maxLines = 5000;
};
