// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"

#include "ircformatter.h"

Buffer::Buffer(const QString &name, Type type, IrcSession *session, QObject *parent)
    : QObject(parent)
    , m_name(name)
    , m_type(type)
    , m_messages(new MessageModel(this))
    , m_users(new UserListModel(this))
    , m_session(session)
{
}

void Buffer::setName(const QString &name)
{
    if (m_name == name)
        return;
    m_name = name;
    emit nameChanged();
}

QString Buffer::topicText() const
{
    return IrcFormatter::strip(m_topic);
}

void Buffer::setTopic(const QString &topic)
{
    if (m_topic == topic)
        return;
    m_topic = topic;
    emit topicChanged();
}

void Buffer::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    emit activeChanged();
}

void Buffer::setCurrent(bool current)
{
    m_current = current;
    if (current)
        m_messages->disarmMarker();
    else
        m_messages->armMarker();
    if (current && (m_unread || m_mention)) {
        m_unread = 0;
        m_mention = false;
        emit unreadChanged();
    }
}

void Buffer::addMessage(const MessageLine &line)
{
    m_messages->append(line);
    emit messageAdded(line);

    if (m_current || line.self)
        return;
    const bool counts = line.kind == MessageModel::Message || line.kind == MessageModel::Action
                        || line.kind == MessageModel::Notice;
    if (!counts)
        return;

    ++m_unread;
    if (line.highlight || m_type == Query)
        m_mention = true;
    emit unreadChanged();
}
