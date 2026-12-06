// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// HexChat's settings, as adIRC can take them over: the networks of its
// network list (servlist.conf) with their server, nick, channels and
// commands on connect; the nick and names of the networks that use the
// global ones, and the highlighted words (hexchat.conf); the ignore list
// (ignore.conf) and the friends (notify.conf).
//
// Never a password. Those of the networks are not kept, only whether there
// is one, to tell the user where to enter theirs. The commands on connect
// that hold one (NickServ IDENTIFY, PASS, OPER, AUTH, HexChat's %p...) and
// the channels that have a key are left out, and said to be.
struct HexChatConfig
{
    // How HexChat signs in to a network (its login method), when the user
    // set it up: the password, if it takes one, is theirs to enter again
    enum class Login {
        None,
        Sasl,           // SASL with the account and its password (PLAIN, SCRAM)
        SaslExternal,   // SASL with a client certificate
        ServerPassword, // the server's password (PASS): a bouncer, mostly
        NickServ,       // a message to NickServ
        Other,          // QuakeNet's CHALLENGEAUTH, a command of the user's
    };

    struct Network
    {
        QString name;
        // The server HexChat connects to: the one selected, or the first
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
        bool autoConnect = false;
        Login login = Login::None;
        // The SASL account (Login::Sasl): the user name, as HexChat uses it
        QString saslUser;
        // Set up or used by the user, unlike the networks HexChat lists for
        // everybody: connecting at startup, a favorite, a password,
        // commands, channels, a nick of its own, logs
        bool used = false;
    };

    // Whether `folder` has HexChat's settings (servlist.conf, hexchat.conf)
    bool found = false;
    QString folder;
    QList<Network> networks;
    // The nick, user name and real name of the networks that use the
    // global ones (hexchat.conf)
    QString nick;
    QString user;
    QString realName;
    // notify.conf
    QStringList friends;
    // ignore.conf, as IgnoreList lines ("mask [type...]")
    QStringList ignores;
    // Its exceptions ("unignore"): adIRC has none
    int ignoreExceptionsLeftOut = 0;
    // hexchat.conf: irc_extra_hilight and irc_no_hilight
    QStringList highlightWords;
    QStringList highlightExceptions;
    // irc_nick_hilight, the nicks whose messages always highlight: adIRC
    // has no such list
    QStringList alwaysHighlightLeftOut;

    // HexChat's folder on this system (with servlist.conf or hexchat.conf),
    // empty if there is none
    static QString defaultFolder();
    static HexChatConfig read(const QString &folder);
    // Whether a command on connect holds a password, or may: it is left out
    static bool holdsPassword(const QString &command);
};
