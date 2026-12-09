// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// Another IRC client's settings, as adIRC can take them over (HexChat,
// mIRC, KVIrc, irssi, WeeChat, Konversation, XChat): its networks with
// their server, nick, channels and commands on connect, the friends, the
// ignore list and the highlighted words.
//
// Never a password. Those of the networks are not kept, only whether there
// is one, to tell the user where to enter theirs. The commands on connect
// that hold one (NickServ IDENTIFY, PASS, OPER, AUTH...) and the channels
// that have a key are left out, and said to be.
struct ClientConfig
{
    // How the client signs in to a network, when the user set it up: the
    // password, if it takes one, is theirs to enter again
    enum class Login {
        None,
        Sasl,           // SASL with the account and its password (PLAIN, SCRAM)
        SaslExternal,   // a client certificate (SASL EXTERNAL, CertFP)
        ServerPassword, // the server's password (PASS): a bouncer, mostly
        NickServ,       // a message to NickServ
        Other,          // QuakeNet's CHALLENGEAUTH, a command of the user's
        Password,       // a password, for what the client does not say (mIRC encodes it with its method)
    };

    struct Network
    {
        QString name;
        // The server the client connects to: the one selected, or the first
        QString host;
        quint16 port = 6667;
        bool tls = false;
        // All the servers of the network, lower case, to know it again
        QStringList hosts;
        QString nick;
        QString user;
        QString realName;
        // The channels to join (those without a key)
        QStringList channels;
        // Those with a key, left out: adIRC joins none with a key
        QStringList keyedChannelsLeftOut;
        QStringList commands;
        // The commands on connect left out, as they hold a password
        int commandsLeftOut = 0;
        // Those left out as they use the client's own identifiers or
        // variables (mIRC's $nick, %name): adIRC knows only $me
        int scriptedCommandsLeftOut = 0;
        // The commands the client sent on joining a channel (irssi's):
        // adIRC has none
        int channelCommandsLeftOut = 0;
        bool autoConnect = false;
        Login login = Login::None;
        // The SASL account (Login::Sasl)
        QString saslUser;
        // The encoding of the network's text, as TextEncoding names it
        // (empty: UTF-8); one adIRC does not have, as the client named it
        QString encoding;
        QString encodingLeftOut;
        // Set up or used by the user, unlike the networks the client lists
        // for everybody: connecting at startup, a favorite, a password,
        // commands, channels, a nick of its own, logs
        bool used = false;
    };

    // The client ("hexchat", "mirc", "kvirc", "irssi", "weechat",
    // "konversation", "xchat")
    QString client;
    // Whether `folder` has the client's settings
    bool found = false;
    QString folder;
    QList<Network> networks;
    // The nick, user name and real name of the networks that use the
    // global ones
    QString nick;
    QString user;
    QString realName;
    QStringList friends;
    // The ignore list, as IgnoreList lines ("mask [type...]")
    QStringList ignores;
    // Its exceptions: adIRC has none
    int ignoreExceptionsLeftOut = 0;
    // The entries adIRC cannot hold: for one network or some channels
    // only, for a text, for a while, with a regular expression, for what
    // it does not ignore apart (joins, actions)
    int ignoresLeftOut = 0;
    QStringList highlightWords;
    // The nicks whose messages never highlight
    QStringList highlightExceptions;
    // The nicks whose messages always highlight: adIRC has no such list
    QStringList alwaysHighlightLeftOut;
    // Highlights adIRC cannot take: regular expressions, identifiers
    QStringList highlightsLeftOut;

    // The client's user commands, as adIRC's personal commands (/alias)
    struct Alias
    {
        QString name;
        QString expansion;
    };
    QList<Alias> aliases;
    // Those using what adIRC has not (the client's variables, its version)
    int aliasesLeftOut = 0;
    // XChat's and HexChat's commands.conf: "NAME x" then "CMD y" lines, the
    // codes turned into adIRC's: %2 $1, &2 $1-, %c $chan, %n $me
    static void readUserCommands(const QStringList &lines, ClientConfig &config);

    struct Client
    {
        QString id;
        QString name;
        // What its own identifiers, variables or commands look like, for
        // the notes on the commands left out ("$nick, %name")
        QString scripts;
    };
    // The clients adIRC takes settings from
    static QList<Client> clients();
    static QString clientName(const QString &id);
    static QString clientScripts(const QString &id);
    // The client's folder on this system, empty if there is none
    static QString defaultFolder(const QString &client);
    static ClientConfig read(const QString &client, const QString &folder);

    // Whether a command on connect holds a password, or may: it is left out
    static bool holdsPassword(const QString &command);
    // Whether it uses the client's identifiers or variables (mIRC's $nick,
    // %name, KVIrc's $chan), but $me, which adIRC knows: it would be sent
    // as it is
    static bool usesScript(const QString &command);
    // A line the client sent to the server as it is (a command it did not
    // know): through /quote when adIRC would read it as one of its own
    // commands (/msg, /away, /help...), but those it sends the same way
    // (/mode, /whois...)
    static QString sentAsIs(const QString &line);
    // A settings file's text: UTF-8, with or without its BOM, UTF-16 with
    // its BOM, or else the system's 8-bit code page, as older Windows
    // programs wrote them
    static QString decode(const QByteArray &bytes);
    // The encoding of a network as HexChat and XChat write it (E=): the
    // charset before the first space ("CP1252 (Windows-1252)"); "IRC",
    // their old Latin-1 and UTF-8 hybrid, and "System" read as UTF-8, as
    // HexChat reads them
    static void takeEncoding(Network &network, const QString &label);
};
