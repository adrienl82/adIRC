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
};

// The scrollback of one buffer.
class MessageModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Messages belong to a Buffer")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Kind { Message, Action, Notice, Join, Part, Quit, Nick, Kick, Mode, Topic, Info, Error, Motd };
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
    Q_INVOKABLE void clear();

signals:
    void countChanged();

private:
    QList<MessageLine> m_lines;
    int m_maxLines = 5000;
};
