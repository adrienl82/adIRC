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
    if (current && (m_unread || m_mentions)) {
        m_unread = 0;
        m_mentions = 0;
        emit unreadChanged();
    }
}

void Buffer::noteSpeaker(const MessageLine &line)
{
    const bool spoken = line.kind == MessageModel::Message || line.kind == MessageModel::Action
                        || line.kind == MessageModel::Notice;
    if (spoken && !line.self && !line.sender.isEmpty() && m_type == Channel) {
        QDateTime &last = m_lastSpoke[line.sender.toLower()];
        if (!last.isValid() || last < line.time)
            last = line.time;
        // Forget those who left long ago
        if (m_lastSpoke.size() > 2000) {
            m_lastSpoke.removeIf([&line](const std::pair<const QString &, QDateTime &> &entry) {
                return entry.second.secsTo(line.time) > ActiveSeconds;
            });
        }
    }
}

bool Buffer::countsAsUnread(const MessageLine &line) const
{
    return !m_current && !line.self
           && (line.kind == MessageModel::Message || line.kind == MessageModel::Action
               || line.kind == MessageModel::Notice);
}

void Buffer::addMessage(const MessageLine &line)
{
    noteSpeaker(line);
    m_messages->append(line);
    emit messageAdded(line);

    if (!countsAsUnread(line))
        return;
    ++m_unread;
    if (isForUser(line, m_type == Query))
        ++m_mentions;
    emit unreadChanged();
}

QList<MessageLine> Buffer::addHistory(const QList<MessageLine> &lines)
{
    const QList<MessageLine> added = m_messages->insertLines(lines, !m_current);
    bool unread = false;
    for (const MessageLine &line : added) {
        noteSpeaker(line);
        emit messageAdded(line);
        if (!countsAsUnread(line))
            continue;
        ++m_unread;
        if (isForUser(line, m_type == Query))
            ++m_mentions;
        unread = true;
    }
    if (unread)
        emit unreadChanged();
    return added;
}

bool Buffer::spokeRecently(const QString &nick, const QDateTime &time) const
{
    const auto it = m_lastSpoke.constFind(nick.toLower());
    return it != m_lastSpoke.cend() && it.value().secsTo(time) <= ActiveSeconds;
}

void Buffer::renameSpeaker(const QString &from, const QString &to)
{
    const auto it = m_lastSpoke.constFind(from.toLower());
    if (it == m_lastSpoke.cend())
        return;
    const QDateTime time = it.value();
    m_lastSpoke.erase(it);
    m_lastSpoke.insert(to.toLower(), time);
}

void Buffer::rememberSpeakers(const QHash<QString, QDateTime> &spoke)
{
    for (auto it = spoke.cbegin(); it != spoke.cend(); ++it) {
        QDateTime &last = m_lastSpoke[it.key()];
        if (!last.isValid() || last < it.value())
            last = it.value();
    }
}
