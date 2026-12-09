// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagemodel.h"

#include "ircformatter.h"
#include "logstore.h"
#include "nickcolor.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

// The log database stores these values
static_assert(int(MessageModel::Message) == LogKind::Message && int(MessageModel::Action) == LogKind::Action
              && int(MessageModel::Notice) == LogKind::Notice && int(MessageModel::Join) == LogKind::Join
              && int(MessageModel::Part) == LogKind::Part && int(MessageModel::Quit) == LogKind::Quit
              && int(MessageModel::Nick) == LogKind::Nick && int(MessageModel::Kick) == LogKind::Kick
              && int(MessageModel::Mode) == LogKind::Mode && int(MessageModel::Topic) == LogKind::Topic
              && int(MessageModel::Netsplit) == LogKind::Netsplit && int(MessageModel::Netjoin) == LogKind::Netjoin);

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_lines.size());
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size())
        return {};
    const MessageLine &l = m_lines.at(index.row());
    switch (role) {
    case TimeRole:        return l.time;
    case TimeTextRole:    return l.time.toString(QStringLiteral("HH:mm"));
    case KindRole:        return l.kind;
    case SenderRole:      return l.sender;
    case SenderColorRole: return nickColor(l.sender);
    case TextRole:        return l.text;
    case HtmlRole:
        if (l.html.isEmpty() && l.redacted)
            l.html = redactedText(l).toHtmlEscaped();
        else if (l.html.isEmpty() && l.kind != Separator && !l.text.isEmpty())
            l.html = IrcFormatter::toHtml(l.text);
        return l.html;
    case HighlightRole:   return l.highlight;
    case SelfRole:        return l.self;
    case BotRole:         return l.bot;
    case QuietRole:       return l.quiet;
    case LinksRole:
        if (!l.linksFound) {
            if (l.kind != Separator && l.kind != Marker)
                l.links = IrcFormatter::links(l.text);
            l.linksFound = true;
        }
        return l.links;
    case PreviewOpenRole: return l.previewOpen;
    case MsgidRole:       return l.msgid;
    case ReplyToRole:     return l.replyTo;
    case ReplySenderRole:
        findReply(index.row());
        return l.replySender;
    case ReplySenderColorRole:
        findReply(index.row());
        return l.replySender.isEmpty() ? QString() : nickColor(l.replySender);
    case ReplyTextRole:
        findReply(index.row());
        return l.replyText;
    case ReactionsRole: {
        QVariantList reactions;
        reactions.reserve(l.reactions.size());
        for (const MessageReaction &r : l.reactions) {
            reactions << QVariantMap{{QStringLiteral("emoji"), r.emoji},
                                     {QStringLiteral("count"), int(r.nicks.size())},
                                     {QStringLiteral("nicks"), r.nicks.join(QStringLiteral(", "))},
                                     {QStringLiteral("mine"), !r.self.isEmpty()}};
        }
        return reactions;
    }
    case RedactedRole:    return l.redacted;
    case SpokenRole:      return spokenText(l);
    }
    return {};
}

bool MessageModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != PreviewOpenRole || !index.isValid() || index.row() >= m_lines.size())
        return false;
    MessageLine &l = m_lines[index.row()];
    if (l.previewOpen != value.toBool()) {
        l.previewOpen = value.toBool();
        emit dataChanged(index, index, {PreviewOpenRole});
    }
    return true;
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {TimeRole, "time"},
        {TimeTextRole, "timeText"},
        {KindRole, "kind"},
        {SenderRole, "sender"},
        {SenderColorRole, "senderColor"},
        {TextRole, "text"},
        {HtmlRole, "html"},
        {HighlightRole, "highlight"},
        {SelfRole, "self"},
        {QuietRole, "quiet"},
        {LinksRole, "links"},
        {PreviewOpenRole, "previewOpen"},
        {MsgidRole, "msgid"},
        {ReplyToRole, "replyTo"},
        {ReplySenderRole, "replySender"},
        {ReplySenderColorRole, "replySenderColor"},
        {ReplyTextRole, "replyText"},
        {ReactionsRole, "reactions"},
        {RedactedRole, "redacted"},
        {SpokenRole, "spoken"},
        {BotRole, "bot"},
    };
}

static bool countsAsNew(const MessageLine &line)
{
    return !line.self
           && (line.kind == MessageModel::Message || line.kind == MessageModel::Action
               || line.kind == MessageModel::Notice);
}

MessageLine MessageModel::separator(const QDateTime &time)
{
    MessageLine l;
    l.time = time;
    l.kind = Separator;
    l.persist = false;
    return l;
}

void MessageModel::trim(int room)
{
    // In chunks, to keep removals rare
    if (m_lines.size() + room <= m_maxLines)
        return;
    const int drop = qMin<int>(qMax<int>(500, int(m_lines.size()) + room - m_maxLines), int(m_lines.size()));
    beginRemoveRows({}, 0, drop - 1);
    m_lines.remove(0, drop);
    endRemoveRows();
    if (m_markerRow >= 0) {
        m_markerRow -= drop;
        if (m_markerRow < 0) {
            m_markerRow = -1;
            m_newLines = 0;
        }
        emit markerChanged();
    }
}

void MessageModel::append(MessageLine line)
{
    trim(1);

    // Not before someone's arrival the filter may hide (MessageFilter)
    const bool marker = m_markerArmed && line.kind != Separator && !line.quiet;
    const bool newDay = line.kind != Separator
                        && (m_lines.isEmpty() || m_lines.last().time.date() != line.time.date());
    const bool isNew = countsAsNew(line);
    const int row = int(m_lines.size());
    beginInsertRows({}, row, row + int(marker) + int(newDay));
    if (marker) {
        MessageLine m = separator(line.time);
        m.kind = Marker;
        m_lines.append(m);
    }
    if (newDay)
        m_lines.append(separator(line.time));
    m_lines.append(std::move(line));
    endInsertRows();

    if (marker) {
        m_markerArmed = false;
        m_markerRow = row;
        m_newLines = 0;
    }
    if (m_markerRow >= 0 && isNew)
        ++m_newLines;
    if (marker || (m_markerRow >= 0 && isNew))
        emit markerChanged();
    emit countChanged();
}

void MessageModel::armMarker()
{
    removeMarker();
    m_markerArmed = true;
}

void MessageModel::removeMarker()
{
    if (m_markerRow < 0)
        return;
    beginRemoveRows({}, m_markerRow, m_markerRow);
    m_lines.removeAt(m_markerRow);
    endRemoveRows();
    m_markerRow = -1;
    m_newLines = 0;
    emit markerChanged();
    emit countChanged();
}

void MessageModel::prependHistory(QList<MessageLine> lines)
{
    QList<MessageLine> block;
    block.reserve(lines.size() + 8);
    QDate day;
    QSet<QString> msgids;
    for (MessageLine &l : lines) {
        if (l.kind == Separator)
            continue;
        if (l.time.date() != day) {
            day = l.time.date();
            block.append(separator(l.time));
        }
        if (!l.msgid.isEmpty())
            msgids.insert(l.msgid);
        block.append(std::move(l));
    }
    if (block.isEmpty())
        return;

    // The lines here already start with a separator, after the "new
    // messages" line perhaps (the server's history came before the logs):
    // drop it when it is the same day
    const int first = !m_lines.isEmpty() && m_lines.first().kind == Marker ? 1 : 0;
    if (first < m_lines.size() && m_lines.at(first).kind == Separator && m_lines.at(first).time.date() == day) {
        beginRemoveRows({}, first, first);
        m_lines.removeAt(first);
        endRemoveRows();
        if (m_markerRow > first)
            --m_markerRow;
    }

    const int added = int(block.size());
    beginInsertRows({}, 0, added - 1);
    block.append(std::move(m_lines));
    m_lines = std::move(block);
    endInsertRows();
    if (m_markerRow >= 0) {
        m_markerRow += added;
        emit markerChanged();
    }
    emit countChanged();
    repliesFound(msgids);
}

namespace {

// Where a line goes among others by time: a day's separator at the start of its day
QDateTime placeTime(const MessageLine &l)
{
    return l.kind == MessageModel::Separator ? l.time.date().startOfDay() : l.time;
}

bool isSpoken(const MessageLine &l)
{
    return l.kind == MessageModel::Message || l.kind == MessageModel::Action || l.kind == MessageModel::Notice;
}

// The same message, shown or logged when it came, and replayed by the
// server: a bouncer may keep whole seconds only
constexpr qint64 kSameMessageMs = 1000;

bool sameMessage(const MessageLine &a, const MessageLine &b)
{
    return a.kind == b.kind && a.text == b.text && a.sender.compare(b.sender, Qt::CaseInsensitive) == 0
           && qAbs(a.time.msecsTo(b.time)) <= kSameMessageMs;
}

} // namespace

int MessageModel::sameRow(int row, const MessageLine &line) const
{
    // Compared with times rather than as durations: much faster with local times
    const QDateTime from = line.time.addMSecs(-kSameMessageMs);
    const QDateTime to = line.time.addMSecs(kSameMessageMs);
    for (int r = row - 1; r >= 0 && placeTime(m_lines.at(r)) >= from; --r) {
        if (sameMessage(m_lines.at(r), line))
            return r;
    }
    for (int r = row; r < m_lines.size() && placeTime(m_lines.at(r)) <= to; ++r) {
        if (sameMessage(m_lines.at(r), line))
            return r;
    }
    return -1;
}

QList<MessageLine> MessageModel::insertLines(QList<MessageLine> lines, bool markNew, const QDateTime &readUpTo)
{
    std::stable_sort(lines.begin(), lines.end(),
                     [](const MessageLine &a, const MessageLine &b) { return a.time < b.time; });
    QList<MessageLine> added;
    QSet<QString> msgids;
    for (MessageLine &line : lines) {
        if (line.kind == Separator || line.kind == Marker || !line.time.isValid())
            continue;
        // After every line that is not later
        int row = int(m_lines.size());
        while (row > 0 && placeTime(m_lines.at(row - 1)) > line.time)
            --row;
        if (const int same = isSpoken(line) ? sameRow(row, line) : -1; same >= 0) {
            // Shown already, without its id (ours, sent without the server's
            // echo): the server's history gives it, for answers and reactions
            MessageLine &shown = m_lines[same];
            if (shown.msgid.isEmpty() && !line.msgid.isEmpty()) {
                shown.msgid = line.msgid;
                if (shown.replyTo.isEmpty())
                    shown.replyTo = line.replyTo;
                msgids.insert(line.msgid);
                emit dataChanged(index(same), index(same),
                                 {MsgidRole, ReplyToRole, ReplySenderRole, ReplySenderColorRole, ReplyTextRole});
            }
            continue;
        }
        if (!line.msgid.isEmpty())
            msgids.insert(line.msgid);

        // The day of the line before (a separator has its own)
        QDate before;
        for (int r = row - 1; r >= 0 && !before.isValid(); --r) {
            if (m_lines.at(r).kind != Marker)
                before = m_lines.at(r).time.date();
        }
        const bool newDay = before != line.time.date();
        const bool marker = (m_markerArmed || (markNew && m_markerRow < 0)) && countsAsNew(line) && !line.quiet
                            && (!readUpTo.isValid() || line.time > readUpTo);

        beginInsertRows({}, row, row + int(marker) + int(newDay));
        int at = row;
        if (marker) {
            MessageLine m = separator(line.time);
            m.kind = Marker;
            m_lines.insert(at++, m);
        }
        if (newDay)
            m_lines.insert(at++, separator(line.time));
        m_lines.insert(at, line);
        endInsertRows();

        const int inserted = int(marker) + int(newDay) + 1;
        if (marker) {
            m_markerArmed = false;
            m_markerRow = row;
            m_newLines = 1;
            emit markerChanged();
        } else if (m_markerRow >= row) {
            m_markerRow += inserted;
            emit markerChanged();
        } else if (m_markerRow >= 0 && countsAsNew(line)) {
            ++m_newLines;
            emit markerChanged();
        }
        added << line;
    }
    if (!added.isEmpty()) {
        trim(0);
        emit countChanged();
    }
    repliesFound(msgids);
    return added;
}

void MessageModel::markReadUpTo(const QDateTime &time)
{
    if (m_markerRow < 0 || !time.isValid())
        return;
    const int from = m_markerRow;
    // The first of the others' messages after it, below the line
    int row = from + 1;
    while (row < m_lines.size() && !(countsAsNew(m_lines.at(row)) && m_lines.at(row).time > time))
        ++row;
    if (row == m_lines.size()) {
        // All of them read: the line waits for what comes next
        removeMarker();
        m_markerArmed = true;
        return;
    }
    // Above the separator of its day, as when it comes
    int to = row;
    if (to - 1 > from && m_lines.at(to - 1).kind == Separator)
        --to;
    if (to == from + 1)
        return; // right above it already

    MessageLine marker = m_lines.at(from);
    beginRemoveRows({}, from, from);
    m_lines.removeAt(from);
    endRemoveRows();
    // One row up, the line out of its place
    const int at = to - 1;
    marker.time = m_lines.at(at).time;
    beginInsertRows({}, at, at);
    m_lines.insert(at, marker);
    endInsertRows();
    m_markerRow = at;
    m_newLines = 0;
    for (int r = at + 1; r < m_lines.size(); ++r) {
        if (countsAsNew(m_lines.at(r)))
            ++m_newLines;
    }
    emit markerChanged();
}

int MessageModel::countAfter(const QDateTime &time, const std::function<bool(const MessageLine &)> &which) const
{
    int count = 0;
    for (const MessageLine &l : m_lines) {
        if (l.kind != Separator && l.kind != Marker && l.time > time && which(l))
            ++count;
    }
    return count;
}

int MessageModel::rowOf(const QString &msgid) const
{
    if (msgid.isEmpty())
        return -1;
    for (int r = int(m_lines.size()) - 1; r >= 0; --r) {
        if (m_lines.at(r).msgid == msgid)
            return r;
    }
    return -1;
}

int MessageModel::rowOfLine(const QDateTime &time, const QString &sender, const QString &text) const
{
    if (!time.isValid())
        return -1;
    for (int r = int(m_lines.size()) - 1; r >= 0; --r) {
        const MessageLine &l = m_lines.at(r);
        const bool spoken = l.kind == Message || l.kind == Action || l.kind == Notice;
        if (spoken && l.time == time && l.sender == sender && l.text == text)
            return r;
    }
    return -1;
}

const MessageLine *MessageModel::message(const QString &msgid) const
{
    const int row = rowOf(msgid);
    return row < 0 ? nullptr : &m_lines.at(row);
}

void MessageModel::findReply(int row) const
{
    const MessageLine &l = m_lines.at(row);
    if (l.replyTo.isEmpty() || l.replyFound)
        return;
    // Before it, most likely; after it, with clocks that differ
    const auto answers = [&l](const MessageLine &message) {
        if (message.msgid != l.replyTo)
            return false;
        l.replyFound = true;
        l.replySender = message.sender;
        l.replyText = message.redacted ? redactedText(message)
                                       : IrcFormatter::strip(message.text).simplified().left(300);
        return true;
    };
    for (int r = row - 1; r >= 0; --r) {
        if (answers(m_lines.at(r)))
            return;
    }
    for (int r = row + 1; r < m_lines.size(); ++r) {
        if (answers(m_lines.at(r)))
            return;
    }
}

void MessageModel::repliesFound(const QSet<QString> &msgids)
{
    if (msgids.isEmpty())
        return;
    for (int r = 0; r < m_lines.size(); ++r) {
        const MessageLine &l = m_lines.at(r);
        if (!l.replyFound && !l.replyTo.isEmpty() && msgids.contains(l.replyTo))
            emit dataChanged(index(r), index(r), {ReplySenderRole, ReplySenderColorRole, ReplyTextRole});
    }
}

namespace {

int nickIndex(const QStringList &nicks, const QString &nick)
{
    for (int i = 0; i < nicks.size(); ++i) {
        if (nicks.at(i).compare(nick, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

} // namespace

const MessageLine *MessageModel::react(const QString &msgid, const QString &emoji, const QString &nick, bool add,
                                       bool self)
{
    const int row = rowOf(msgid);
    if (row < 0 || emoji.isEmpty() || emoji.size() > MaxReactionLength || nick.isEmpty())
        return nullptr;
    MessageLine &l = m_lines[row];
    const auto it = std::find_if(l.reactions.begin(), l.reactions.end(),
                                 [&emoji](const MessageReaction &r) { return r.emoji == emoji; });
    if (add) {
        if (it == l.reactions.end()) {
            if (l.reactions.size() >= MaxReactionKinds)
                return nullptr;
            l.reactions.append({emoji, {nick}, self ? nick : QString()});
        } else if (self) {
            if (!it->self.isEmpty())
                return nullptr;
            it->self = nick;
            if (nickIndex(it->nicks, nick) < 0)
                it->nicks.append(nick);
        } else {
            if (nickIndex(it->nicks, nick) >= 0)
                return nullptr;
            it->nicks.append(nick);
        }
    } else {
        if (it == l.reactions.end())
            return nullptr;
        // The user's under the nick they reacted as
        const QString who = self ? it->self : nick;
        const int i = who.isEmpty() ? -1 : nickIndex(it->nicks, who);
        if (i < 0)
            return nullptr;
        it->nicks.removeAt(i);
        if (self || it->self.compare(who, Qt::CaseInsensitive) == 0)
            it->self.clear();
        if (it->nicks.isEmpty())
            l.reactions.erase(it);
    }
    emit dataChanged(index(row), index(row), {ReactionsRole});
    return &l;
}

const MessageLine *MessageModel::redact(const QString &msgid, const QString &by, const QString &reason)
{
    const int row = rowOf(msgid);
    if (row < 0)
        return nullptr;
    MessageLine &l = m_lines[row];
    if (l.redacted || (l.kind != Message && l.kind != Action && l.kind != Notice))
        return nullptr;
    l.redacted = true;
    l.redactedBy = by;
    l.redactReason = IrcFormatter::strip(reason).simplified();
    l.text.clear();
    l.html.clear();
    l.links.clear();
    l.linksFound = true;
    l.previewOpen = false;
    l.reactions.clear();
    emit dataChanged(index(row), index(row));
    // The answers to it no longer quote what it said
    for (int r = 0; r < m_lines.size(); ++r) {
        const MessageLine &answer = m_lines.at(r);
        if (answer.replyFound && answer.replyTo == msgid) {
            answer.replyFound = false;
            emit dataChanged(index(r), index(r), {ReplySenderRole, ReplySenderColorRole, ReplyTextRole});
        }
    }
    return &l;
}

QString MessageModel::redactedText(const MessageLine &line)
{
    const bool byOther = !line.redactedBy.isEmpty() && line.redactedBy.compare(line.sender, Qt::CaseInsensitive) != 0;
    if (byOther) {
        return line.redactReason.isEmpty() ? tr("Message deleted by %1").arg(line.redactedBy)
                                           : tr("Message deleted by %1: %2").arg(line.redactedBy, line.redactReason);
    }
    return line.redactReason.isEmpty() ? tr("Message deleted") : tr("Message deleted: %1").arg(line.redactReason);
}

QString MessageModel::spokenText(const MessageLine &line)
{
    if (line.kind == Separator || line.kind == Marker)
        return {};
    const bool spoken = line.kind == Message || line.kind == Action || line.kind == Notice;
    if (!spoken || line.sender.isEmpty())
        return line.redacted ? redactedText(line) : IrcFormatter::strip(line.text).simplified();
    const QString text = line.redacted ? redactedText(line) : IrcFormatter::strip(line.text).simplified();
    // A bot says it is one
    const QString sender = line.bot ? tr("%1 (bot)").arg(line.sender) : line.sender;
    if (line.kind == Notice)
        return tr("Notice from %1: %2").arg(sender, text);
    if (line.kind == Action && !line.redacted)
        return sender + u' ' + text;
    return tr("%1: %2").arg(sender, text);
}

bool MessageModel::hasOwnReaction(const QString &msgid, const QString &emoji) const
{
    if (const MessageLine *l = message(msgid)) {
        for (const MessageReaction &r : l->reactions) {
            if (r.emoji == emoji)
                return !r.self.isEmpty();
        }
    }
    return false;
}

QString MessageModel::encodeReactions(const QList<MessageReaction> &reactions)
{
    if (reactions.isEmpty())
        return {};
    QJsonArray array;
    for (const MessageReaction &r : reactions) {
        QJsonObject o{{QStringLiteral("emoji"), r.emoji}, {QStringLiteral("nicks"), QJsonArray::fromStringList(r.nicks)}};
        if (!r.self.isEmpty())
            o.insert(QStringLiteral("self"), r.self);
        array.append(o);
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QList<MessageReaction> MessageModel::decodeReactions(const QString &text)
{
    QList<MessageReaction> reactions;
    if (text.isEmpty())
        return reactions;
    const QJsonArray array = QJsonDocument::fromJson(text.toUtf8()).array();
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        MessageReaction r;
        r.emoji = o.value(QStringLiteral("emoji")).toString();
        for (const QJsonValue &nick : o.value(QStringLiteral("nicks")).toArray()) {
            if (!nick.toString().isEmpty() && nickIndex(r.nicks, nick.toString()) < 0)
                r.nicks << nick.toString();
        }
        r.self = o.value(QStringLiteral("self")).toString();
        if (r.emoji.isEmpty() || r.emoji.size() > MaxReactionLength || r.nicks.isEmpty())
            continue;
        if (nickIndex(r.nicks, r.self) < 0)
            r.self.clear();
        reactions << r;
        if (reactions.size() == MaxReactionKinds)
            break;
    }
    return reactions;
}

QDateTime MessageModel::lastMessageTime(const QDateTime &before) const
{
    QDateTime last;
    for (const MessageLine &l : m_lines) {
        if (isSpoken(l) && (!before.isValid() || l.time < before) && (!last.isValid() || l.time > last))
            last = l.time;
    }
    return last;
}

void MessageModel::refreshHtml()
{
    if (m_lines.isEmpty())
        return;
    for (const MessageLine &l : std::as_const(m_lines))
        l.html.clear();
    emit dataChanged(index(0), index(int(m_lines.size()) - 1), {HtmlRole});
}

void MessageModel::clear()
{
    beginResetModel();
    m_lines.clear();
    endResetModel();
    m_markerArmed = false;
    if (m_markerRow >= 0) {
        m_markerRow = -1;
        m_newLines = 0;
        emit markerChanged();
    }
    emit countChanged();
}
