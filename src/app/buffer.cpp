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
    m_typingTimer.setSingleShot(true);
    connect(&m_typingTimer, &QTimer::timeout, this, [this] { typingUpdated(m_typing.expire(Typing::now())); });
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

void Buffer::setTopic(const QString &topic, const QString &setBy, const QDateTime &time)
{
    if (m_topic == topic && m_topicSetBy == setBy && m_topicTime == time)
        return;
    m_topic = topic;
    m_topicSetBy = setBy;
    m_topicTime = time;
    emit topicChanged();
}

void Buffer::setTopicAuthor(const QString &setBy, const QDateTime &time)
{
    if (m_topicSetBy == setBy && m_topicTime == time)
        return;
    m_topicSetBy = setBy;
    m_topicTime = time;
    emit topicChanged();
}

QVariantMap Buffer::modesMap() const
{
    QVariantMap map;
    for (auto it = m_modes.cbegin(); it != m_modes.cend(); ++it)
        map.insert(QString(it.key()), it.value());
    return map;
}

void Buffer::setModes(const QMap<QChar, QString> &modes)
{
    if (m_modesKnown && m_modes == modes)
        return;
    m_modes = modes;
    m_modesKnown = true;
    emit modesChanged();
}

void Buffer::setMode(QChar mode, bool set, const QString &value)
{
    if (set) {
        if (m_modes.contains(mode) && m_modes.value(mode) == value)
            return;
        m_modes.insert(mode, value);
    } else if (m_modes.remove(mode) == 0) {
        return;
    }
    emit modesChanged();
}

void Buffer::setCreated(const QDateTime &created)
{
    if (m_created == created)
        return;
    m_created = created;
    emit modesChanged();
}

MaskListModel *Buffer::maskList(const QString &mode)
{
    return mode.size() == 1 && m_type == Channel ? ensureMaskList(mode.at(0)) : nullptr;
}

MaskListModel *Buffer::ensureMaskList(QChar mode)
{
    MaskListModel *&list = m_maskLists[mode];
    if (!list)
        list = new MaskListModel(mode, this);
    return list;
}

void Buffer::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (active)
        setJoinError({});
    // Out of the channel: its modes and lists are no longer followed
    if (!active && m_type == Channel) {
        m_modes.clear();
        m_modesKnown = false;
        m_created = {};
        emit modesChanged();
        for (MaskListModel *list : std::as_const(m_maskLists))
            list->reset();
    }
    emit activeChanged();
}

void Buffer::setJoinError(const QString &reason)
{
    if (m_joinError == reason)
        return;
    m_joinError = reason;
    emit joinErrorChanged();
}

void Buffer::setCurrent(bool current)
{
    m_current = current;
    if (current)
        m_messages->disarmMarker();
    else
        m_messages->armMarker();
    if (current && (m_unread || m_highlights)) {
        m_unread = 0;
        m_highlights = 0;
        emit unreadChanged();
    }
}

void Buffer::setShownApart(bool shown)
{
    if (m_shownApart == shown)
        return;
    m_shownApart = shown;
    if (shown && (m_unread || m_highlights)) {
        m_unread = 0;
        m_highlights = 0;
        emit unreadChanged();
    }
}

bool Buffer::markReadUpTo(const QDateTime &time)
{
    if (!time.isValid() || (m_readUpTo.isValid() && time <= m_readUpTo))
        return false;
    m_readUpTo = time;
    if (!isShown())
        m_messages->markReadUpTo(time);
    if (m_unread > 0) {
        // Of the unread messages, those after it are left
        const int unread = qMin(m_unread, m_messages->countAfter(time, &Buffer::isSpokenByOthers));
        const int highlights = qMin(m_highlights, m_messages->countAfter(time, [](const MessageLine &l) {
            return isSpokenByOthers(l) && l.highlight;
        }));
        if (unread != m_unread || highlights != m_highlights) {
            m_unread = unread;
            m_highlights = highlights;
            emit unreadChanged();
        }
    }
    return true;
}

void Buffer::replyTo(const QString &msgid)
{
    const MessageLine *message = m_messages->message(msgid);
    if (!message)
        return;
    m_replyMsgid = msgid;
    m_replySender = message->sender;
    m_replyText = IrcFormatter::strip(message->text).simplified().left(300);
    emit replyChanged();
}

void Buffer::cancelReply()
{
    if (m_replyMsgid.isEmpty())
        return;
    m_replyMsgid.clear();
    m_replySender.clear();
    m_replyText.clear();
    emit replyChanged();
}

QString Buffer::takeReply()
{
    const QString msgid = m_replyMsgid;
    cancelReply();
    return msgid;
}

int Buffer::mentionCount() const
{
    // Each line as the conversation wants it, the settings aside
    const bool query = m_type == Query;
    return (wants(m_notifyLevel, query, true, true, true) ? m_highlights : 0)
           + (wants(m_notifyLevel, query, false, true, true) ? m_unread - m_highlights : 0);
}

void Buffer::setNotifyLevel(NotifyLevel level)
{
    if (m_notifyLevel == level)
        return;
    m_notifyLevel = level;
    emit notifyLevelChanged();
    if (m_unread > 0)
        emit unreadChanged();
}

void Buffer::noteSpeaker(const MessageLine &line)
{
    if (isSpokenByOthers(line) && !line.sender.isEmpty() && m_type == Channel) {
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
    return !isShown() && isSpokenByOthers(line) && !line.redacted
           && (!m_readUpTo.isValid() || line.time > m_readUpTo);
}

void Buffer::noteTyping(const QString &nick, Typing::State state)
{
    typingUpdated(m_typing.notify(nick, state, Typing::now()));
}

void Buffer::stopTyping(const QString &nick)
{
    typingUpdated(m_typing.remove(nick));
}

void Buffer::renameTyping(const QString &from, const QString &to)
{
    typingUpdated(m_typing.rename(from, to));
}

void Buffer::clearTyping()
{
    typingUpdated(m_typing.clear());
}

void Buffer::typingUpdated(bool changed)
{
    const qint64 next = m_typing.next();
    if (next < 0)
        m_typingTimer.stop();
    else
        m_typingTimer.start(int(qBound<qint64>(0, next - Typing::now() + 1, Typing::People::PausedFor)));
    if (changed)
        emit typingChanged();
}

void Buffer::addMessage(const MessageLine &line)
{
    // Their message ends their typing (not one of the server's history)
    if (isSpokenByOthers(line) && !line.replayed)
        stopTyping(line.sender);
    noteSpeaker(line);
    m_messages->append(line);
    emit messageAdded(line);
    if (line.kind == MessageModel::Error)
        emit errorAdded(line.text);

    if (!countsAsUnread(line))
        return;
    ++m_unread;
    if (line.highlight)
        ++m_highlights;
    emit unreadChanged();
}

QList<MessageLine> Buffer::addHistory(const QList<MessageLine> &lines)
{
    const QList<MessageLine> added = m_messages->insertLines(lines, !isShown(), m_readUpTo);
    bool unread = false;
    for (const MessageLine &line : added) {
        noteSpeaker(line);
        emit messageAdded(line);
        if (!countsAsUnread(line))
            continue;
        ++m_unread;
        if (line.highlight)
            ++m_highlights;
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
