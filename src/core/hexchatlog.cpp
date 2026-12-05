// SPDX-License-Identifier: GPL-3.0-or-later
#include "hexchatlog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>

#include <vector>

namespace {

constexpr int kBatchSize = 2000;

bool isChannelName(QStringView name)
{
    return !name.isEmpty() && QStringView(u"#&!+").contains(name.front());
}

// Services and bots that take passwords: their conversations are not imported
bool isService(const QString &nick)
{
    static const QStringList services = {
        QStringLiteral("nickserv"), QStringLiteral("chanserv"), QStringLiteral("memoserv"),
        QStringLiteral("operserv"), QStringLiteral("hostserv"), QStringLiteral("botserv"),
        QStringLiteral("saslserv"), QStringLiteral("global"),   QStringLiteral("alis"),
        QStringLiteral("x"),        QStringLiteral("q"),        QStringLiteral("*status"),
    };
    const QString lower = nick.toLower();
    return services.contains(lower) || lower.endsWith(QLatin1String("serv")) || lower.contains(u'@');
}

// The user identifying (or registering) by mistake in a conversation
bool isSensitive(const QString &text)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*/?(?:(?:msg|query|quote|raw|notice)\s+\S+\s+)?(?:(?:ns|cs|nickserv|chanserv)\s+)?)"
                       R"((?:identify|login|auth|register|ghost|recover|regain|release|setpass)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

int monthNumber(QStringView name)
{
    // English (HexChat's C locale) and French (its translated time stamps)
    static const QHash<QString, int> months = {
        {QStringLiteral("jan"), 1},   {QStringLiteral("janv"), 1}, {QStringLiteral("feb"), 2},
        {QStringLiteral("févr"), 2},  {QStringLiteral("fevr"), 2}, {QStringLiteral("fév"), 2},
        {QStringLiteral("mar"), 3},   {QStringLiteral("mars"), 3}, {QStringLiteral("apr"), 4},
        {QStringLiteral("avr"), 4},   {QStringLiteral("may"), 5},  {QStringLiteral("mai"), 5},
        {QStringLiteral("jun"), 6},   {QStringLiteral("juin"), 6}, {QStringLiteral("jul"), 7},
        {QStringLiteral("juil"), 7},  {QStringLiteral("aug"), 8},  {QStringLiteral("août"), 8},
        {QStringLiteral("aout"), 8},  {QStringLiteral("sep"), 9},  {QStringLiteral("sept"), 9},
        {QStringLiteral("oct"), 10},  {QStringLiteral("nov"), 11}, {QStringLiteral("dec"), 12},
        {QStringLiteral("déc"), 12},
    };
    QString key = name.toString().toLower();
    if (key.endsWith(u'.'))
        key.chop(1);
    return months.value(key, 0);
}

QString stripModePrefix(QString nick)
{
    while (nick.size() > 1 && QStringView(u"~&@%+!").contains(nick.front()))
        nick.remove(0, 1);
    return nick;
}

// "+vv" "a b": the mode letters, one per target, then the targets
QString modeText(const QString &setter, QChar sign, QChar letter, const QString &targets)
{
    const QStringList list = targets.split(u' ', Qt::SkipEmptyParts);
    QString modes(sign);
    for (qsizetype i = 0; i < qMax<qsizetype>(1, list.size()); ++i)
        modes += letter;
    if (!list.isEmpty())
        modes += u' ' + list.join(u' ');
    return QStringLiteral("%1 sets mode %2").arg(setter, modes);
}

struct ModeEvent
{
    QRegularExpression re;
    QChar sign;
    QChar letter;
};

// HexChat's mode events: setter in group 1, targets (if any) in group 2
const std::vector<ModeEvent> &modeEvents()
{
    static const std::vector<ModeEvent> events = [] {
        const auto re = [](const char *pattern) { return QRegularExpression(QString::fromUtf8(pattern)); };
        return std::vector<ModeEvent>{
            {re(R"(^(\S+) gives channel operator status to (.+)$)"), u'+', u'o'},
            {re(R"(^(\S+) a donné l'état d'opérateur de canal à (.+)$)"), u'+', u'o'},
            {re(R"(^(\S+) removes channel operator status from (.+)$)"), u'-', u'o'},
            {re(R"(^(\S+) a enlevé l'état d'opérateur de canal à (.+)$)"), u'-', u'o'},
            {re(R"(^(\S+) gives channel half-operator status to (.+)$)"), u'+', u'h'},
            {re(R"(^(\S+) a donné l'état de demi-opérateur de canal à (.+)$)"), u'+', u'h'},
            {re(R"(^(\S+) removes channel half-operator status from (.+)$)"), u'-', u'h'},
            {re(R"(^(\S+) a enlevé l'état de demi-opérateur de canal à (.+)$)"), u'-', u'h'},
            {re(R"(^(\S+) gives voice to (.+)$)"), u'+', u'v'},
            {re(R"(^(\S+) a donné la parole à (.+)$)"), u'+', u'v'},
            {re(R"(^(\S+) removes voice from (.+)$)"), u'-', u'v'},
            {re(R"(^(\S+) a enlevé la parole à (.+)$)"), u'-', u'v'},
            {re(R"(^(\S+) sets ban on (\S+)$)"), u'+', u'b'},
            {re(R"(^(\S+) a banni (\S+)$)"), u'+', u'b'},
            {re(R"(^(\S+) removes ban on (\S+)$)"), u'-', u'b'},
            {re(R"(^(\S+) supprime l'état de bannissement de (\S+)$)"), u'-', u'b'},
            {re(R"(^(\S+) sets quiet on (\S+)$)"), u'+', u'q'},
            {re(R"(^(\S+) rend (\S+) muet$)"), u'+', u'q'},
            {re(R"(^(\S+) removes quiet on (\S+)$)"), u'-', u'q'},
            {re(R"(^(\S+) ne rend plus (\S+) muet$)"), u'-', u'q'},
            {re(R"(^(\S+) sets exempt on (\S+)$)"), u'+', u'e'},
            {re(R"(^(\S+) removes exempt on (\S+)$)"), u'-', u'e'},
            {re(R"(^(\S+) sets invite exempt on (\S+)$)"), u'+', u'I'},
            {re(R"(^(\S+) removes invite exempt on (\S+)$)"), u'-', u'I'},
            {re(R"(^(\S+) sets channel limit to (\d+)$)"), u'+', u'l'},
            {re(R"(^(\S+) a mis la limite du canal à (\d+)$)"), u'+', u'l'},
            {re(R"(^(\S+) removes user limit$)"), u'-', u'l'},
            {re(R"(^(\S+) a enlevé la limite du nombre d'utilisateurs$)"), u'-', u'l'},
            {re(R"(^(\S+) sets channel keyword to (\S+)$)"), u'+', u'k'},
            {re(R"(^(\S+) removes channel keyword$)"), u'-', u'k'},
        };
    }();
    return events;
}

} // namespace

// ---------------------------------------------------------------------------
// HexChatLogParser
// ---------------------------------------------------------------------------

HexChatLogParser::HexChatLogParser(const QString &buffer, const QStringList &ownNicks)
    : m_buffer(buffer)
    , m_channel(isChannelName(buffer))
{
    QStringList alternatives;
    for (const QString &nick : ownNicks) {
        const QString n = nick.trimmed();
        if (n.isEmpty() || m_ownNicks.contains(n, Qt::CaseInsensitive))
            continue;
        m_ownNicks << n;
        m_known.insert(n.toLower());
        alternatives << QRegularExpression::escape(n);
    }
    if (!m_channel)
        m_known.insert(buffer.toLower()); // the other side of the conversation
    // A nick is a word of its own: nick characters include []\`^{}|-_
    if (!alternatives.isEmpty()) {
        m_mention = QRegularExpression(
            QStringLiteral(R"((?<![\w\[\]\\`^{}|-])(?:%1)(?![\w\[\]\\`^{}|-]))").arg(alternatives.join(u'|')),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    }
}

void HexChatLogParser::rewind()
{
    m_year = 0;
    m_month = 0;
    m_last = {};
    m_currentNick.clear();
}

bool HexChatLogParser::isOwn(const QString &nick) const
{
    return m_ownNicks.contains(nick, Qt::CaseInsensitive)
           || (!m_currentNick.isEmpty() && nick.compare(m_currentNick, Qt::CaseInsensitive) == 0);
}

bool HexChatLogParser::mentionsMe(const QString &text) const
{
    return m_mention.isValid() && !m_mention.pattern().isEmpty() && m_mention.match(text).hasMatch();
}

// "**** BEGIN LOGGING AT Tue Aug  6 17:46:58 2024" (or translated) sets the
// year; "Aug 06 17:46:57 " (or "déc. 05 ...") starts a line
bool HexChatLogParser::readTime(const QString &line, qsizetype &bodyStart)
{
    static const QRegularExpression stamp(QStringLiteral(R"(^(\S{3,5}) (\d\d) (\d\d):(\d\d):(\d\d) )"));
    const QRegularExpressionMatch m = stamp.match(line);
    if (!m.hasMatch() || m_year == 0)
        return false;
    const int month = monthNumber(m.capturedView(1));
    if (month == 0)
        return false;
    // No year in the stamps: follow the months from the last header
    if (month < m_month - 6)
        ++m_year;
    else if (m_month != 0 && month > m_month + 6)
        --m_year;
    m_month = month;
    const QDate date(m_year, month, m.capturedView(2).toInt());
    const QTime time(m.capturedView(3).toInt(), m.capturedView(4).toInt(), m.capturedView(5).toInt());
    if (!date.isValid() || !time.isValid())
        return false;
    m_last = QDateTime(date, time);
    bodyStart = m.capturedEnd(0);
    return true;
}

void HexChatLogParser::learn(const QString &line)
{
    if (line.startsWith(QLatin1String("**** ")))
        return;
    static const QRegularExpression stamp(QStringLiteral(R"(^\S{3,5} \d\d \d\d:\d\d:\d\d )"));
    const QRegularExpressionMatch m = stamp.match(line);
    const QStringView body = QStringView(line).mid(m.hasMatch() ? m.capturedEnd(0) : 0);
    Line ignored;
    QStringList nicks;
    parseBody(body, ignored, &nicks);
    for (const QString &nick : std::as_const(nicks))
        m_known.insert(nick.toLower());
}

bool HexChatLogParser::parse(const QString &line, Line &out)
{
    if (line.startsWith(QLatin1String("**** "))) {
        static const QRegularExpression header(
            QStringLiteral(R"((\w{3}) (\w{3}) +(\d{1,2}) (\d\d):(\d\d):(\d\d) (\d{4})\s*$)"));
        const QRegularExpressionMatch m = header.match(line);
        if (m.hasMatch()) {
            m_year = m.capturedView(7).toInt();
            m_month = monthNumber(m.capturedView(2));
            const QDate date(m_year, m_month, m.capturedView(3).toInt());
            const QTime time(m.capturedView(4).toInt(), m.capturedView(5).toInt(), m.capturedView(6).toInt());
            if (date.isValid() && time.isValid())
                m_last = QDateTime(date, time);
            m_currentNick.clear(); // a new session
        }
        return false;
    }

    qsizetype bodyStart = 0;
    if (!readTime(line, bodyStart)) {
        // A line without a time stamp (stamps were off): the last known time
        if (!m_last.isValid() || line.isEmpty() || line.front().isDigit())
            return false;
        bodyStart = 0;
    }

    out = Line();
    out.time = m_last;
    const Body kept = parseBody(QStringView(line).mid(bodyStart), out, nullptr);
    if (kept == Body::Kept)
        return true;
    if (kept == Body::Skip)
        return false;

    // A "*" line that is no event HexChat knows: an action, when it starts
    // with someone who appears in this conversation
    const QStringView event = QStringView(line).mid(bodyStart + 2);
    const qsizetype space = event.indexOf(u' ');
    const QString first = (space < 0 ? event : event.left(space)).toString();
    if (space < 0 || !m_known.contains(first.toLower()))
        return false;
    out.kind = LogKind::Action;
    out.sender = first;
    out.text = event.mid(space + 1).toString();
    out.self = isOwn(first);
    if (out.self && isSensitive(out.text))
        return false;
    out.highlight = !out.self && mentionsMe(out.text);
    return true;
}

HexChatLogParser::Body HexChatLogParser::parseBody(QStringView body, Line &out, QStringList *nicks)
{
    const qsizetype tab = body.indexOf(u'\t');
    if (tab <= 0)
        return Body::Skip;
    const QStringView left = body.left(tab);
    const QString text = body.mid(tab + 1).toString();

    // <nick> message
    if (left.size() > 2 && left.front() == u'<' && left.back() == u'>') {
        const QString nick = stripModePrefix(left.mid(1, left.size() - 2).toString());
        if (nicks) {
            *nicks << nick;
            return Body::Kept;
        }
        out.kind = LogKind::Message;
        out.sender = nick;
        out.text = text;
        out.self = isOwn(nick);
        if (out.self && isSensitive(text))
            return Body::Skip;
        out.highlight = !out.self && mentionsMe(text);
        return Body::Kept;
    }

    // -nick- notice, -nick/#channel- channel notice
    if (left.size() > 2 && left.front() == u'-' && left.back() == u'-' && !left.startsWith(u"->")) {
        QString nick = left.mid(1, left.size() - 2).toString();
        QString channel;
        if (const qsizetype slash = nick.indexOf(u'/'); slash > 0) {
            channel = nick.mid(slash + 1);
            nick.truncate(slash);
        }
        // Services and servers: their notices can repeat a password
        if (nick.contains(u'.') || isService(nick))
            return Body::Skip;
        // In a channel log, the private notices HexChat showed there
        if (m_channel ? channel.compare(m_buffer, Qt::CaseInsensitive) != 0
                      : !(nick.compare(m_buffer, Qt::CaseInsensitive) == 0 || isOwn(nick)))
            return Body::Skip;
        if (nicks) {
            *nicks << nick;
            return Body::Kept;
        }
        out.kind = LogKind::Notice;
        out.sender = nick;
        out.text = text;
        out.self = isOwn(nick);
        out.highlight = !out.self && mentionsMe(text);
        return Body::Kept;
    }

    if (left != u"*")
        return Body::Skip; // >nick< and ->nick<-: what the user sent elsewhere
    return parseEvent(text, out, nicks);
}

// HexChat's events, in English and French, written in adIRC's words
HexChatLogParser::Body HexChatLogParser::parseEvent(const QString &event, Line &out, QStringList *nicks)
{
    const auto re = [](const char *pattern) { return QRegularExpression(QString::fromUtf8(pattern)); };
    const auto withReason = [](const QString &text, const QString &reason) {
        return reason.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, reason);
    };
    QRegularExpressionMatch m;
    const auto matches = [&](const QRegularExpression &a, const QRegularExpression &b) {
        m = a.match(event);
        if (!m.hasMatch())
            m = b.match(event);
        return m.hasMatch();
    };

    if (event.contains(QLatin1String(") has joined")) || event.contains(QLatin1String(") vient de rentrer"))) {
        static const QRegularExpression en = re(R"(^(\S+) \(([^)]*)\) has joined(?: \S+)?$)");
        static const QRegularExpression fr = re(R"(^(\S+) \(([^)]*)\) vient de rentrer(?: .*)?$)");
        if (matches(en, fr)) {
            const QString nick = m.captured(1);
            if (nicks) {
                *nicks << nick;
                return Body::Kept;
            }
            out.kind = LogKind::Join;
            out.sender = nick;
            out.self = false;
            out.text = isOwn(nick) ? QStringLiteral("You have joined %1").arg(m_buffer)
                                   : QStringLiteral("%1 (%2) has joined").arg(nick, m.captured(2));
            return Body::Kept;
        }
    }

    if (event.contains(QLatin1String(" has quit")) || event.contains(QStringLiteral(" a quitté"))) {
        static const QRegularExpression en = re(R"(^(\S+) has quit(?: \((.*)\))?$)");
        static const QRegularExpression fr = re(R"(^(\S+) a quitté(?: \((.*)\))?$)");
        if (matches(en, fr)) {
            const QString nick = m.captured(1);
            if (nicks) {
                *nicks << nick;
                return Body::Kept;
            }
            out.kind = LogKind::Quit;
            out.sender = nick;
            out.text = withReason(QStringLiteral("%1 has quit").arg(nick), m.captured(2));
            return Body::Kept;
        }
    }

    if (event.contains(QLatin1String(") has left")) || event.contains(QLatin1String(") est parti"))) {
        static const QRegularExpression en = re(R"(^(\S+) \(([^)]*)\) has left(?: [#&!+]\S*)?(?: \((.*)\))?$)");
        static const QRegularExpression fr = re(R"(^(\S+) \(([^)]*)\) est parti(?: de [#&!+]\S*)?(?: \((.*)\))?$)");
        if (matches(en, fr)) {
            const QString nick = m.captured(1);
            if (nicks) {
                *nicks << nick;
                return Body::Kept;
            }
            out.kind = LogKind::Part;
            out.sender = nick;
            out.text = isOwn(nick) ? QStringLiteral("You have left %1").arg(m_buffer)
                                   : withReason(QStringLiteral("%1 has left").arg(nick), m.captured(3));
            return Body::Kept;
        }
    }

    if (event.contains(QLatin1String(" is now known as ")) || event.contains(QLatin1String(" est maintenant connu sous le nom de "))) {
        static const QRegularExpression en = re(R"(^(\S+) is now known as (\S+)$)");
        static const QRegularExpression fr = re(R"(^(\S+) est maintenant connu sous le nom de (\S+)$)");
        if (matches(en, fr)) {
            const QString oldNick = m.captured(1);
            const QString newNick = m.captured(2);
            if (nicks) {
                *nicks << oldNick << newNick;
                return Body::Kept;
            }
            if (isOwn(oldNick))
                m_currentNick = newNick;
            out.kind = LogKind::Nick;
            out.sender = newNick;
            out.text = QStringLiteral("%1 is now known as %2").arg(oldNick, newNick);
            return Body::Kept;
        }
    }

    if (event.startsWith(QLatin1String("You are now known as ")) || event.startsWith(QLatin1String("Votre pseudonyme est maintenant "))) {
        static const QRegularExpression en = re(R"(^You are now known as (\S+)$)");
        static const QRegularExpression fr = re(R"(^Votre pseudonyme est maintenant (\S+)$)");
        if (matches(en, fr)) {
            const QString newNick = m.captured(1);
            if (nicks) {
                *nicks << newNick;
                return Body::Kept;
            }
            m_currentNick = newNick;
            out.kind = LogKind::Nick;
            out.sender = newNick;
            out.text = QStringLiteral("You are now known as %1").arg(newNick);
            return Body::Kept;
        }
    }

    if (event.startsWith(QLatin1String("Now talking on ")) || event.startsWith(QLatin1String("Vous parlez maintenant sur "))) {
        if (nicks || !m_channel)
            return Body::Skip;
        out.kind = LogKind::Join;
        out.sender = m_currentNick.isEmpty() ? m_ownNicks.value(0) : m_currentNick;
        out.text = QStringLiteral("You have joined %1").arg(m_buffer);
        return Body::Kept;
    }

    if (event.contains(QLatin1String(" has kicked ")) || event.contains(QStringLiteral(" a expulsé "))) {
        static const QRegularExpression en = re(R"(^(\S+) has kicked (\S+) from (\S+)(?: \((.*)\))?$)");
        static const QRegularExpression fr = re(R"(^(\S+) a expulsé (\S+) de (\S+)(?: \((.*)\))?$)");
        if (matches(en, fr)) {
            if (nicks) {
                *nicks << m.captured(1) << m.captured(2);
                return Body::Kept;
            }
            out.kind = LogKind::Kick;
            out.sender = m.captured(1);
            out.text = QStringLiteral("%1 was kicked by %2 (%3)").arg(m.captured(2), m.captured(1), m.captured(4));
            return Body::Kept;
        }
    }

    if (event.startsWith(QLatin1String("You have been kicked from ")) || event.startsWith(QStringLiteral("Vous avez été expulsé de "))) {
        static const QRegularExpression en = re(R"(^You have been kicked from (\S+) by (\S+)(?: \((.*)\))?$)");
        static const QRegularExpression fr = re(R"(^Vous avez été expulsé de (\S+) par (\S+)(?: \((.*)\))?$)");
        if (matches(en, fr)) {
            if (nicks) {
                *nicks << m.captured(2);
                return Body::Kept;
            }
            out.kind = LogKind::Kick;
            out.sender = m.captured(2);
            out.text = QStringLiteral("You were kicked from %1 by %2 (%3)").arg(m.captured(1), m.captured(2), m.captured(3));
            return Body::Kept;
        }
    }

    if (event.contains(QLatin1String(" has changed the topic to: ")) || event.contains(QStringLiteral(" a modifié le sujet pour : "))) {
        static const QRegularExpression en = re(R"(^(\S+) has changed the topic to: (.*)$)");
        static const QRegularExpression fr = re(R"(^(\S+) a modifié le sujet pour : (.*)$)");
        if (matches(en, fr)) {
            if (nicks) {
                *nicks << m.captured(1);
                return Body::Kept;
            }
            out.kind = LogKind::Topic;
            out.sender = m.captured(1);
            out.text = QStringLiteral("%1 changed the topic to: %2").arg(m.captured(1), m.captured(2));
            return Body::Kept;
        }
    }

    // Channel modes
    if (event.contains(QLatin1String(" sets mode ")) || event.contains(QLatin1String(" a mis le mode "))) {
        static const QRegularExpression en = re(R"(^(\S+) sets mode ([+-][A-Za-z]+) on (\S+)$)");
        static const QRegularExpression fr = re(R"(^(\S+) a mis le mode ([+-][A-Za-z]+) sur (\S+)$)");
        if (matches(en, fr)) {
            if (m.captured(3).compare(m_buffer, Qt::CaseInsensitive) != 0)
                return Body::Skip; // a user mode, not this channel's
            if (nicks) {
                *nicks << m.captured(1);
                return Body::Kept;
            }
            out.kind = LogKind::Mode;
            out.sender = m.captured(1);
            out.text = QStringLiteral("%1 sets mode %2").arg(m.captured(1), m.captured(2));
            return Body::Kept;
        }
    }
    for (const ModeEvent &mode : modeEvents()) {
        m = mode.re.match(event);
        if (!m.hasMatch())
            continue;
        if (nicks) {
            *nicks << m.captured(1);
            if (mode.letter == u'o' || mode.letter == u'h' || mode.letter == u'v')
                *nicks << m.captured(2).split(u' ', Qt::SkipEmptyParts);
            return Body::Kept;
        }
        out.kind = LogKind::Mode;
        out.sender = m.captured(1);
        out.text = modeText(m.captured(1), mode.sign, mode.letter, m.captured(2));
        return Body::Kept;
    }
    return Body::Unknown;
}

// ---------------------------------------------------------------------------
// HexChatImport
// ---------------------------------------------------------------------------

namespace {

struct HexChatNetwork
{
    QString name;
    QStringList hosts; // lower case, without the port
    QStringList nicks;
};

// servlist.conf: "N=name" starts a network; S= servers, I= and i= nicks.
// Nothing else is read (it holds passwords).
QList<HexChatNetwork> readServerList(const QString &path)
{
    QList<HexChatNetwork> networks;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return networks;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.size() < 2 || line.at(1) != u'=')
            continue;
        const QChar key = line.at(0);
        const QString value = line.mid(2).trimmed();
        if (key == u'N') {
            networks.append({value, {}, {}});
        } else if (!networks.isEmpty() && key == u'S') {
            QString host = value.section(u'/', 0, 0).trimmed().toLower();
            if (!host.isEmpty() && !networks.last().hosts.contains(host))
                networks.last().hosts << host;
        } else if (!networks.isEmpty() && (key == u'I' || key == u'i') && !value.isEmpty()) {
            networks.last().nicks << value;
        }
    }
    return networks;
}

// hexchat.conf: irc_nick1..3 only
QStringList readNicks(const QString &path)
{
    QStringList nicks;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return nicks;
    static const QRegularExpression re(QStringLiteral(R"(^irc_nick[123]\s*=\s*(\S+)\s*$)"));
    while (!file.atEnd()) {
        const QRegularExpressionMatch m = re.match(QString::fromUtf8(file.readLine()).trimmed());
        if (m.hasMatch())
            nicks << m.captured(1);
    }
    return nicks;
}

// HexChat names log folders after the network, with the characters files
// cannot have replaced by "_"
QString folderName(const QString &network)
{
    QString out = network;
    for (QChar &c : out) {
        if (QStringView(u"\\/:*?\"<>|").contains(c))
            c = u'_';
    }
    return out;
}

QString domainOf(const QString &host)
{
    const QStringList labels = host.split(u'.', Qt::SkipEmptyParts);
    return labels.size() >= 2 ? labels.mid(labels.size() - 2).join(u'.') : host;
}

// The adIRC log key for a HexChat network folder
QString logKeyFor(const QString &folder, const QList<HexChatNetwork> &networks, const QHash<QString, QString> &keys)
{
    const HexChatNetwork *network = nullptr;
    for (const HexChatNetwork &n : networks) {
        if (folderName(n.name).compare(folder, Qt::CaseInsensitive) == 0) {
            network = &n;
            break;
        }
    }
    const QStringList hosts = network ? network->hosts : QStringList{folder.toLower()};
    for (const QString &host : hosts) {
        if (keys.contains(host))
            return keys.value(host);
    }
    // Another server of the same network: irc.example.org and eu.example.org
    for (const QString &host : hosts) {
        for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
            if (domainOf(it.key()) == domainOf(host))
                return it.value();
        }
    }
    return hosts.isEmpty() ? folder.toLower() : hosts.first();
}

// The conversation of a log file, empty for server tabs and services
QString conversationOf(const QString &baseName, const QString &folder, const QList<HexChatNetwork> &networks)
{
    if (baseName.isEmpty() || baseName.compare(QLatin1String("server"), Qt::CaseInsensitive) == 0
        || baseName.compare(folder, Qt::CaseInsensitive) == 0)
        return {};
    if (isChannelName(baseName))
        return baseName;
    // Nicks have no dots (server tabs named after a server or network do),
    // and these files are named after a network too
    if (baseName.contains(u'.') || baseName.contains(u' ') || isService(baseName))
        return {};
    for (const HexChatNetwork &n : networks) {
        if (folderName(n.name).compare(baseName, Qt::CaseInsensitive) == 0)
            return {};
    }
    return baseName;
}

QString lineOf(const QByteArray &raw)
{
    qsizetype size = raw.size();
    while (size > 0 && (raw.at(size - 1) == '\n' || raw.at(size - 1) == '\r'))
        --size;
    return QString::fromUtf8(raw.constData(), size);
}

} // namespace

QString HexChatImport::defaultFolder()
{
    QStringList candidates;
#ifdef Q_OS_WIN
    candidates << qEnvironmentVariable("APPDATA") + QStringLiteral("/HexChat");
#endif
    candidates << QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/hexchat")
               << QDir::homePath() + QStringLiteral("/.config/hexchat")
               << QDir::homePath() + QStringLiteral("/Library/Application Support/HexChat");
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c + QStringLiteral("/logs")).isDir())
            return QDir::cleanPath(c);
    }
    return {};
}

HexChatImportResult HexChatImport::run(LogStore &store, const HexChatImportOptions &options, const Progress &progress)
{
    HexChatImportResult result;
    const QDir logs(QDir(options.folder).filePath(QStringLiteral("logs")));
    if (!logs.exists()) {
        result.error = QStringLiteral("No HexChat logs in %1").arg(QDir::toNativeSeparators(logs.path()));
        return result;
    }
    if (!store.isOpen()) {
        result.error = QStringLiteral("The log database is not open");
        return result;
    }

    const QList<HexChatNetwork> networks = readServerList(QDir(options.folder).filePath(QStringLiteral("servlist.conf")));
    QStringList ownNicks = options.ownNicks;
    ownNicks << readNicks(QDir(options.folder).filePath(QStringLiteral("hexchat.conf")));
    for (const HexChatNetwork &n : networks)
        ownNicks << n.nicks;
    ownNicks.removeDuplicates();

    struct Job
    {
        QString path;
        QString name; // network folder/file
        QString network;
        QString buffer;
    };
    QList<Job> jobs;
    const QStringList folders = logs.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &folder : folders) {
        const QDir dir(logs.filePath(folder));
        const QString key = logKeyFor(folder, networks, options.networkKeys);
        bool used = false;
        const QStringList files = dir.entryList({QStringLiteral("*.log")}, QDir::Files, QDir::Name);
        for (const QString &file : files) {
            const QString conversation = conversationOf(file.chopped(4), folder, networks);
            if (conversation.isEmpty())
                continue;
            jobs.append({dir.filePath(file), folder + u'/' + file, key, conversation});
            used = true;
        }
        if (used)
            result.networks << QStringLiteral("%1 -> %2").arg(folder, key);
    }

    int done = 0;
    for (const Job &job : std::as_const(jobs)) {
        if (progress)
            progress(job.name, done, int(jobs.size()));
        ++done;

        QFile file(job.path);
        if (!file.open(QIODevice::ReadOnly)) {
            result.error = QStringLiteral("Cannot read %1: %2").arg(QDir::toNativeSeparators(job.path), file.errorString());
            return result;
        }
        ++result.files;
        const QString metaKey = metaPrefix() + job.name;
        const qint64 importedUpTo = store.metaValue(metaKey).toLongLong();
        if (importedUpTo >= file.size())
            continue; // nothing new

        // Older than what adIRC logged itself in this buffer
        const QDateTime cutoff = store.firstTime(job.network, job.buffer, LogOrigin::Live);

        HexChatLogParser parser(job.buffer, ownNicks);
        while (!file.atEnd())
            parser.learn(lineOf(file.readLine()));
        parser.rewind();
        file.seek(0);

        QList<LogEntry> batch;
        batch.reserve(kBatchSize);
        qint64 position = 0;
        HexChatLogParser::Line line;
        while (!file.atEnd()) {
            const QByteArray raw = file.readLine();
            position += raw.size();
            if (!parser.parse(lineOf(raw), line))
                continue;
            if (position <= importedUpTo) {
                ++result.alreadyImported;
                continue;
            }
            if (cutoff.isValid() && line.time >= cutoff) {
                ++result.overlapping;
                continue;
            }
            LogEntry e;
            e.network = job.network;
            e.buffer = job.buffer;
            e.time = line.time;
            e.kind = line.kind;
            e.sender = line.sender;
            e.text = line.text;
            e.self = line.self;
            e.highlight = line.highlight;
            e.searchable = line.kind == LogKind::Message || line.kind == LogKind::Action
                           || line.kind == LogKind::Notice || line.kind == LogKind::Topic;
            e.origin = LogOrigin::HexChat;
            batch.append(e);
            if (batch.size() >= kBatchSize) {
                // The progress goes with the lines: an interrupted import resumes here
                if (!store.append(batch, {{metaKey, QString::number(position)}})) {
                    result.error = store.lastError();
                    return result;
                }
                result.imported += batch.size();
                batch.clear();
                QThread::msleep(1); // let adIRC write its own lines if it is running
            }
        }
        if (!store.append(batch, {{metaKey, QString::number(position)}})) {
            result.error = store.lastError();
            return result;
        }
        result.imported += batch.size();
    }
    if (progress)
        progress({}, done, int(jobs.size()));

    store.checkpoint();
    result.ok = true;
    return result;
}
