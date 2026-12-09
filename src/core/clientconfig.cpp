// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientconfig.h"

#include "hexchatconfig.h"
#include "irssiconfig.h"
#include "konversationconfig.h"
#include "kvircconfig.h"
#include "mircconfig.h"
#include "textencoding.h"
#include "weechatconfig.h"
#include "xchatconfig.h"

#include <QRegularExpression>

#include <optional>
#include <QStringDecoder>

QList<ClientConfig::Client> ClientConfig::clients()
{
    return {
        {QStringLiteral("hexchat"), QStringLiteral("HexChat"), QString()},
        {QStringLiteral("mirc"), QStringLiteral("mIRC"), QStringLiteral("$nick, %name")},
        {QStringLiteral("kvirc"), QStringLiteral("KVIrc"), QStringLiteral("$chan.name, %name")},
        {QStringLiteral("irssi"), QStringLiteral("irssi"), QStringLiteral("$C, $tag, /window")},
        {QStringLiteral("weechat"), QStringLiteral("WeeChat"), QStringLiteral("$channel, ${…}, /buffer")},
        {QStringLiteral("konversation"), QStringLiteral("Konversation"), QStringLiteral("%B, /amsg, /exec")},
        {QStringLiteral("xchat"), QStringLiteral("XChat"), QStringLiteral("%c, /allchan, /timer")},
    };
}

QString ClientConfig::clientName(const QString &id)
{
    for (const Client &c : clients()) {
        if (c.id == id)
            return c.name;
    }
    return {};
}

QString ClientConfig::clientScripts(const QString &id)
{
    for (const Client &c : clients()) {
        if (c.id == id)
            return c.scripts;
    }
    return {};
}

QString ClientConfig::defaultFolder(const QString &client)
{
    if (client == QLatin1String("hexchat"))
        return HexChatConfig::defaultFolder();
    if (client == QLatin1String("mirc"))
        return MircConfig::defaultFolder();
    if (client == QLatin1String("kvirc"))
        return KvircConfig::defaultFolder();
    if (client == QLatin1String("irssi"))
        return IrssiConfig::defaultFolder();
    if (client == QLatin1String("weechat"))
        return WeechatConfig::defaultFolder();
    if (client == QLatin1String("konversation"))
        return KonversationConfig::defaultFolder();
    if (client == QLatin1String("xchat"))
        return XChatConfig::defaultFolder();
    return {};
}

ClientConfig ClientConfig::read(const QString &client, const QString &folder)
{
    ClientConfig config;
    if (client == QLatin1String("hexchat"))
        config = HexChatConfig::read(folder);
    else if (client == QLatin1String("mirc"))
        config = MircConfig::read(folder);
    else if (client == QLatin1String("kvirc"))
        config = KvircConfig::read(folder);
    else if (client == QLatin1String("irssi"))
        config = IrssiConfig::read(folder);
    else if (client == QLatin1String("weechat"))
        config = WeechatConfig::read(folder);
    else if (client == QLatin1String("konversation"))
        config = KonversationConfig::read(folder);
    else if (client == QLatin1String("xchat"))
        config = XChatConfig::read(folder);
    config.client = client;
    return config;
}

bool ClientConfig::holdsPassword(const QString &command)
{
    // Signing in (NickServ, Q, X, a bouncer, an IRC operator), HexChat's %p
    // (the network's password), or a channel joined with its key
    static const QRegularExpression secret(
        QStringLiteral(R"(%p|\b(?:identify|ident|id|login|auth|authenticate|pass|passwd|password|ghost|recover|)"
                       R"(regain|release|register|oper)\b|^/?\s*j(?:oin)?\s+\S+\s+\S)"),
        QRegularExpression::CaseInsensitiveOption);
    return secret.match(command.trimmed()).hasMatch();
}

bool ClientConfig::usesScript(const QString &command)
{
    static const QRegularExpression script(QStringLiteral(R"(\$(?!me\b)[a-z]|%[a-z])"),
                                           QRegularExpression::CaseInsensitiveOption);
    return script.match(command).hasMatch();
}

QString ClientConfig::sentAsIs(const QString &line)
{
    // Sent the same way by adIRC
    static const QStringList asSent{
        QStringLiteral("join"),  QStringLiteral("mode"), QStringLiteral("whois"), QStringLiteral("nick"),
        QStringLiteral("names"), QStringLiteral("list"), QStringLiteral("invite"),
    };
    // adIRC's commands (IrcSession::processCommand, runConnectCommands)
    static const QStringList adirc{
        QStringLiteral("j"),          QStringLiteral("part"),    QStringLiteral("leave"),
        QStringLiteral("msg"),        QStringLiteral("privmsg"), QStringLiteral("query"),
        QStringLiteral("q"),          QStringLiteral("me"),      QStringLiteral("notice"),
        QStringLiteral("quit"),       QStringLiteral("disconnect"), QStringLiteral("connect"),
        QStringLiteral("reconnect"),  QStringLiteral("server"),  QStringLiteral("topic"),
        QStringLiteral("wi"),         QStringLiteral("away"),    QStringLiteral("back"),
        QStringLiteral("op"),         QStringLiteral("deop"),    QStringLiteral("voice"),
        QStringLiteral("devoice"),    QStringLiteral("kick"),    QStringLiteral("ctcp"),
        QStringLiteral("dcc"),        QStringLiteral("raw"),     QStringLiteral("quote"),
        QStringLiteral("close"),      QStringLiteral("clear"),   QStringLiteral("ignore"),
        QStringLiteral("unignore"),   QStringLiteral("notify"),  QStringLiteral("unnotify"),
        QStringLiteral("friends"),    QStringLiteral("channel"), QStringLiteral("help"),
    };
    QString name = line.section(u' ', 0, 0).toLower();
    if (name.startsWith(u'/'))
        name.remove(0, 1);
    return adirc.contains(name) && !asSent.contains(name) ? QStringLiteral("quote ") + line : line;
}

void ClientConfig::takeEncoding(Network &network, const QString &label)
{
    const QString charset = label.trimmed().section(u' ', 0, 0);
    if (charset.isEmpty() || charset.compare(QLatin1String("IRC"), Qt::CaseInsensitive) == 0
        || charset.compare(QLatin1String("System"), Qt::CaseInsensitive) == 0)
        return;
    const std::optional<TextEncoding> encoding = TextEncoding::named(charset);
    if (!encoding)
        network.encodingLeftOut = label.trimmed();
    else if (!encoding->isUtf8())
        network.encoding = encoding->name();
}

// One of XChat's user commands in adIRC's words, if it can be: %2..%9 the
// words after the command, &2..&9 the line from there, %c the channel, %n
// the nick, %% a %; any other code (version, time, server...) cannot
static std::optional<QString> xchatAlias(const QString &command)
{
    QString out;
    for (qsizetype i = 0; i < command.size(); ++i) {
        const QChar c = command.at(i);
        if ((c == u'%' || c == u'&') && i + 1 < command.size()) {
            const QChar next = command.at(i + 1);
            if (next >= u'2' && next <= u'9') {
                out += u'$' + QString::number(next.digitValue() - 1) + (c == u'&' ? QStringLiteral("-") : QString());
                ++i;
                continue;
            }
            if (c == u'%' && next == u'c') {
                out += QStringLiteral("$chan");
                ++i;
                continue;
            }
            if (c == u'%' && next == u'n') {
                out += QStringLiteral("$me");
                ++i;
                continue;
            }
            if (c == u'%' && next == u'%') {
                out += u'%';
                ++i;
                continue;
            }
            if (c == u'%' && next.isLetter())
                return std::nullopt;
        }
        out += c == u'$' ? QStringLiteral("$$") : QString(c);
    }
    return out.trimmed();
}

void ClientConfig::readUserCommands(const QStringList &lines, ClientConfig &config)
{
    QString name;
    for (const QString &line : lines) {
        if (line.startsWith(u'#'))
            continue;
        if (line.startsWith(QLatin1String("NAME "), Qt::CaseInsensitive)) {
            name = line.mid(5).trimmed();
        } else if (line.startsWith(QLatin1String("CMD "), Qt::CaseInsensitive) && !name.isEmpty()) {
            const auto expansion = xchatAlias(line.mid(4));
            static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_-]{1,32}$"));
            if (!expansion || expansion->isEmpty() || !valid.match(name).hasMatch() || holdsPassword(*expansion)) {
                ++config.aliasesLeftOut;
            } else {
                // Several of a name: XChat runs them all
                bool merged = false;
                for (Alias &a : config.aliases) {
                    if (a.name.compare(name, Qt::CaseInsensitive) == 0) {
                        a.expansion += QStringLiteral(" | ") + *expansion;
                        merged = true;
                    }
                }
                if (!merged)
                    config.aliases.append({name.toLower(), *expansion});
            }
            name.clear();
        }
    }
}

QString ClientConfig::decode(const QByteArray &bytes)
{
    if (bytes.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(bytes.mid(3));
    if (bytes.startsWith("\xFF\xFE")) {
        QStringDecoder utf16(QStringDecoder::Utf16LE);
        return utf16(bytes.mid(2));
    }
    if (bytes.startsWith("\xFE\xFF")) {
        QStringDecoder utf16(QStringDecoder::Utf16BE);
        return utf16(bytes.mid(2));
    }
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8(bytes);
    if (!utf8.hasError())
        return text;
#ifdef Q_OS_WIN
    QStringDecoder local(QStringDecoder::System);
#else
    QStringDecoder local(QStringDecoder::Latin1);
#endif
    return local(bytes);
}
