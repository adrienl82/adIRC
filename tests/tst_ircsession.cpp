// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"
#include "fakeserver.h"
#include "ircsession.h"
#include "masklistmodel.h"

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;

// A session (IrcSession) against a scripted server: what it asks, and what
// the channels and their windows learn from the answers
class TestIrcSession : public QObject
{
    Q_OBJECT

    FakeServer *server = nullptr;
    IrcSession *session = nullptr;

    // Connected as adrien to the end of the welcome, then in #adirc: an
    // operator there, or not; the server offering these capabilities
    void join(bool op = true, const QByteArray &caps = {})
    {
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.realName = u"Real Name"_s;
        config.connection.autoReconnect = false;
        config.logKey = u"test"_s;
        session = new IrcSession(config, nullptr, this);
        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien"));
        if (!caps.isEmpty()) {
            QTRY_VERIFY(server->sent("CAP LS 302"));
            server->send(":srv CAP * LS :" + caps);
            // "CAP REQ :a b", or "CAP REQ a" for one alone
            QTRY_VERIFY(!server->lineStarting("CAP REQ ").isEmpty());
            QString asked = server->lineStarting("CAP REQ ").mid(8);
            if (asked.startsWith(u':'))
                asked.remove(0, 1);
            server->send(":srv CAP * ACK :" + asked.toUtf8());
            QTRY_VERIFY(server->sent("CAP END"));
        }
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 005 adrien PREFIX=(qaohv)~&@%+ CHANMODES=beI,k,l,imnpst TOPICLEN=300 "
                     ":are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_VERIFY(session->isConnected());
        server->send(":adrien!u@adrien.example JOIN #adirc");
        server->send(":srv 332 adrien #adirc :The \x02topic\x02");
        server->send(":srv 333 adrien #adirc alice!a@alice.example 1764000000");
        server->send(QByteArray(":srv 353 adrien = #adirc :") + (op ? "@" : "") + "adrien ~alice +bob");
        server->send(":srv 366 adrien #adirc :End of /NAMES list.");
        QTRY_VERIFY(channel() && channel()->isActive());
        QTRY_COMPARE(channel()->users()->count(), 3);
    }

    Buffer *channel() const { return session ? session->findBuffer(u"#adirc"_s) : nullptr; }

    // Connected as adrien to the end of the welcome of a server such as
    // ircu (QuakeNet, Undernet: no CAP), with channels to join and connect
    // commands
    void welcome(const QStringList &autojoin, const QStringList &commands = {})
    {
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.realName = u"Real Name"_s;
        config.connection.autoReconnect = false;
        config.connection.autojoin = autojoin;
        config.commands = commands;
        config.logKey = u"test"_s;
        session = new IrcSession(config, nullptr, this);
        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien"));
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 005 adrien WHOX PREFIX=(ov)@+ CHANTYPES=#& CASEMAPPING=rfc1459 "
                     ":are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_VERIFY(session->isConnected());
    }

    // What came before was handled: the server's PING answered after it
    void sync(const QByteArray &token)
    {
        server->send(":srv PING :" + token);
        QTRY_VERIFY(server->sent("PONG " + token));
    }

    qsizetype joins() const { return server->lines.filter(QRegularExpression(u"^JOIN "_s)).size(); }

    // The texts of the lines of a buffer
    static QStringList texts(const Buffer *buffer)
    {
        QStringList out;
        const MessageModel *model = buffer->messages();
        for (int row = 0; row < model->rowCount(); ++row)
            out << model->data(model->index(row), MessageModel::TextRole).toString();
        return out;
    }

    // Whether a line of the channel or the console says this
    bool shown(const QString &text) const
    {
        for (const Buffer *b : {channel(), session->serverBuffer()}) {
            for (const QString &line : texts(b)) {
                if (line.contains(text))
                    return true;
            }
        }
        return false;
    }

    static QStringList masks(const MaskListModel *list)
    {
        QStringList out;
        for (int row = 0; row < list->rowCount(); ++row)
            out << list->data(list->index(row), MaskListModel::MaskRole).toString();
        return out;
    }

    static QDateTime at(qint64 seconds) { return QDateTime::fromSecsSinceEpoch(seconds); }

    // Long enough for lines the connection paces (5 at once, then one every 600 ms)
    static constexpr int kSendMs = 20000;

    static QString lastText(const Buffer *buffer)
    {
        const MessageModel *m = buffer->messages();
        return m->data(m->index(m->rowCount() - 1), MessageModel::TextRole).toString();
    }

    // The lines the client sent from `first` to `last`, both included
    QStringList sentBetween(const QString &first, const QString &last) const
    {
        const qsizetype from = server->lines.indexOf(first);
        const qsizetype to = server->lines.indexOf(last, from);
        return from < 0 || to < 0 ? QStringList() : server->lines.mid(from, to - from + 1);
    }

    // Connected as adrien to a soju bouncer offering these capabilities: to
    // the bouncer itself, or to one of its networks (with channels to join,
    // which the bouncer joins itself); to the end of the welcome, or of the
    // capabilities
    void soju(const QByteArray &caps, const QString &network = {}, bool welcome = true)
    {
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.realName = u"Real Name"_s;
        config.connection.autoReconnect = false;
        config.connection.bouncerNetwork = network;
        if (!network.isEmpty())
            config.connection.autojoin = {u"#adirc"_s};
        config.logKey = network.isEmpty() ? u"soju"_s : u"soju/"_s + network;
        session = new IrcSession(config, nullptr, this);
        session->connection()->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :" + caps);
        QTRY_VERIFY(!server->lineStarting("CAP REQ ").isEmpty());
        QString asked = server->lineStarting("CAP REQ ").mid(8);
        if (asked.startsWith(u':'))
            asked.remove(0, 1);
        server->send(":srv CAP * ACK :" + asked.toUtf8());
        if (!network.isEmpty())
            QTRY_VERIFY(server->lines.contains(u"BOUNCER BIND "_s + network));
        QTRY_VERIFY(server->sent("CAP END"));
        if (!welcome)
            return;
        server->send(":srv 001 adrien :Welcome");
        server->send(network.isEmpty() ? QByteArray(":srv 005 adrien CHANTYPES=# :are supported by this server")
                                       : ":srv 005 adrien CHANTYPES=# BOUNCER_NETID=" + network.toUtf8()
                                             + " :are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_VERIFY(session->isConnected());
    }

    // The networks of the bouncer, as QML has them: "id label" each
    QStringList bouncerList() const
    {
        QStringList out;
        for (const QVariant &item : session->bouncerNetworkList()) {
            const QVariantMap network = item.toMap();
            out << network.value(u"id"_s).toString() + u' ' + network.value(u"label"_s).toString();
        }
        return out;
    }

private slots:
    void init()
    {
        server = new FakeServer;
        QVERIFY(server->port() > 0);
    }

    void cleanup()
    {
        delete session;
        session = nullptr;
        delete server;
        server = nullptr;
    }

    void topic()
    {
        join();
        Buffer *b = channel();
        QCOMPARE(b->topic(), u"The \x02topic\x02"_s);
        QCOMPARE(b->topicText(), u"The topic"_s);
        QCOMPARE(b->topicSetBy(), u"alice!a@alice.example"_s);
        QCOMPARE(b->topicTime(), at(1764000000));
        QVERIFY(!shown(u"1764000000"_s)); // who set it is not a line
        QCOMPARE(session->topicLength(), 300);

        // Someone changes it
        QSignalSpy changed(b, &Buffer::topicChanged);
        server->send(":bob!b@bob.example TOPIC #adirc :Something else");
        QTRY_COMPARE(b->topic(), u"Something else"_s);
        QCOMPARE(b->topicSetBy(), u"bob"_s);
        QVERIFY(qAbs(b->topicTime().secsTo(QDateTime::currentDateTime())) < 60);
        QCOMPARE(changed.count(), 1);

        // Asked again (/topic): the same, its author kept meanwhile
        server->send(":srv 332 adrien #adirc :Something else");
        server->send(":srv 333 adrien #adirc bob 1765000000");
        QTRY_COMPARE(b->topicTime(), at(1765000000));
        QCOMPARE(b->topicSetBy(), u"bob"_s);

        // Changed here: one line, or none
        session->setTopic(b, u"Line one\nline two"_s);
        QTRY_VERIFY(server->sent("TOPIC #adirc :Line one line two"));
        session->setTopic(b, QString());
        QTRY_VERIFY(server->sent("TOPIC #adirc :"));
        session->setTopic(session->serverBuffer(), u"no"_s);

        server->send(":srv 331 adrien #adirc :No topic is set");
        QTRY_COMPARE(b->topic(), QString());
        QCOMPARE(b->topicSetBy(), QString());
        QVERIFY(!b->topicTime().isValid());
    }

    void modes()
    {
        join();
        Buffer *b = channel();
        QVERIFY(!b->modesKnown());

        // Asked without a word
        session->requestChannelModes(b);
        QTRY_VERIFY(server->sent("MODE #adirc"));
        server->send(":srv 324 adrien #adirc +ntkl secret 50");
        server->send(":srv 329 adrien #adirc 1700000000");
        QTRY_VERIFY(b->modesKnown());
        QCOMPARE(b->modesMap(), (QVariantMap{{u"n"_s, QString()}, {u"t"_s, QString()},
                                             {u"k"_s, u"secret"_s}, {u"l"_s, u"50"_s}}));
        QTRY_COMPARE(b->created(), at(1700000000));
        QVERIFY(!shown(u"secret"_s));
        QVERIFY(!shown(u"1700000000"_s));

        // As they change
        QSignalSpy changed(b, &Buffer::modesChanged);
        server->send(":alice!a@alice.example MODE #adirc +im-t");
        QTRY_VERIFY(b->modes().contains(u'm'));
        QVERIFY(b->modes().contains(u'i'));
        QVERIFY(!b->modes().contains(u't'));
        server->send(":alice!a@alice.example MODE #adirc -k+k secret other");
        QTRY_COMPARE(b->modes().value(u'k'), u"other"_s);
        server->send(":alice!a@alice.example MODE #adirc -l+o bob");
        QTRY_VERIFY(!b->modes().contains(u'l'));
        QVERIFY(b->users()->member(u"bob"_s).value(u"modes"_s).toString().contains(u'o'));
        QVERIFY(!b->modes().contains(u'o'));
        QCOMPARE(b->modes().keys(), (QList<QChar>{u'i', u'k', u'm', u'n'}));
        QVERIFY(changed.count() >= 4);

        // Asked by the user: shown
        session->sendInput(b, u"/mode #adirc"_s);
        QTRY_COMPARE(server->count("MODE #adirc"), 2);
        server->send(":srv 324 adrien #adirc +ikmn other");
        server->send(":srv 329 adrien #adirc 1700000000");
        QTRY_VERIFY(shown(u"Modes of #adirc: +ikmn other"_s));
        QTRY_VERIFY(shown(u"#adirc was created on"_s));

        // Changed here
        session->setChannelMode(b, u"m"_s, false);
        QTRY_VERIFY(server->sent("MODE #adirc -m"));
        session->setChannelMode(b, u"k"_s, false); // with the key known
        QTRY_VERIFY(server->sent("MODE #adirc -k other"));
        session->setChannelMode(b, u"k"_s, true, u" new "_s);
        QTRY_VERIFY(server->sent("MODE #adirc +k new"));
        session->setChannelMode(b, u"l"_s, true, u"25"_s);
        QTRY_VERIFY(server->sent("MODE #adirc +l 25"));
        session->setChannelMode(b, u"l"_s, false);
        QTRY_VERIFY(server->sent("MODE #adirc -l"));
        session->setChannelMode(b, u"b"_s, true, u"*!*@spam.example"_s);
        QTRY_VERIFY(server->sent("MODE #adirc +b *!*@spam.example"));
        // Not a value, or none where one is needed
        const qsizetype sent = server->lines.size();
        session->setChannelMode(b, u"k"_s, true, u"two words"_s);
        session->setChannelMode(b, u"l"_s, true);
        session->setChannelMode(b, u"nt"_s, true);
        session->setChannelMode(session->serverBuffer(), u"m"_s, true);
        session->sendInput(b, u"/quote PING :check"_s);
        QTRY_VERIFY(server->sent("PING :check"));
        QCOMPARE(server->lines.size(), sent + 1);

        // Out of the channel: no longer known
        server->send(":adrien!u@adrien.example PART #adirc");
        QTRY_VERIFY(!b->isActive());
        QVERIFY(!b->modesKnown());
        QVERIFY(b->modes().isEmpty());
        QVERIFY(!b->created().isValid());
        session->requestChannelModes(b);
        session->sendInput(b, u"/quote PING :after"_s);
        QTRY_VERIFY(server->sent("PING :after"));
        QCOMPARE(server->count("MODE #adirc"), 2);
    }

    void lists()
    {
        join();
        Buffer *b = channel();
        MaskListModel *bans = b->maskList(u"b"_s);
        QVERIFY(bans);
        QCOMPARE(bans, b->maskList(u"b"_s));
        QCOMPARE(bans->state(), MaskListModel::Unknown);
        QVERIFY(!session->serverBuffer()->maskList(u"b"_s));

        session->requestMaskList(b, u"b"_s);
        session->requestMaskList(b, u"b"_s); // on its way: not asked twice
        QCOMPARE(bans->state(), MaskListModel::Loading);
        QTRY_VERIFY(server->sent("MODE #adirc +b"));
        server->send(":srv 367 adrien #adirc *!*@old.example alice!a@alice.example 1700000000");
        server->send(":srv 367 adrien #adirc nobody!*@*");
        server->send(":srv 367 adrien #adirc *!*@newer.example bob 1760000000");
        server->send(":srv 368 adrien #adirc :End of channel ban list");
        QTRY_COMPARE(bans->state(), MaskListModel::Loaded);
        QCOMPARE(server->count("MODE #adirc +b"), 1);
        // The newest first, those of unknown time last
        QCOMPARE(masks(bans), (QStringList{u"*!*@newer.example"_s, u"*!*@old.example"_s, u"nobody!*@*"_s}));
        QCOMPARE(bans->count(), 3);
        const QModelIndex old = bans->index(1);
        QCOMPARE(old.data(MaskListModel::SetByRole).toString(), u"alice!a@alice.example"_s);
        QCOMPARE(old.data(MaskListModel::SetByNickRole).toString(), u"alice"_s);
        QCOMPARE(old.data(MaskListModel::TimeRole).toDateTime(), at(1700000000));
        QVERIFY(!bans->index(2).data(MaskListModel::TimeRole).toDateTime().isValid());
        QVERIFY(!shown(u"old.example"_s));
        QVERIFY(!shown(u"End of channel ban list"_s));

        // As bans are set and unset
        QSignalSpy inserted(bans, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(bans, &QAbstractItemModel::rowsRemoved);
        server->send(":alice!a@alice.example MODE #adirc +b-b *!*@new.example *!*@OLD.example");
        QTRY_COMPARE(removed.count(), 1);
        QCOMPARE(inserted.count(), 1);
        QCOMPARE(bans->count(), 3);
        QCOMPARE(masks(bans), (QStringList{u"*!*@new.example"_s, u"*!*@newer.example"_s, u"nobody!*@*"_s}));
        QCOMPARE(bans->index(0).data(MaskListModel::SetByRole).toString(), u"alice!a@alice.example"_s);
        server->send(":alice!a@alice.example MODE #adirc +b *!*@NEW.example"); // already there
        server->send(":alice!a@alice.example MODE #adirc -b *!*@unknown.example");
        server->send(":alice!a@alice.example MODE #adirc +e *!*@not.asked"); // a list not known
        session->sendInput(b, u"/quote PING :live"_s);
        QTRY_VERIFY(server->sent("PING :live"));
        server->send(":srv PONG srv :live");
        QTRY_VERIFY(texts(b).last().contains(u"+e *!*@not.asked"_s));
        QCOMPARE(bans->count(), 3);
        QCOMPARE(b->maskList(u"e"_s)->state(), MaskListModel::Unknown);
        QCOMPARE(b->maskList(u"e"_s)->count(), 0);

        // Filtered
        bans->setFilter(u" NEW "_s);
        QCOMPARE(bans->filter(), u"NEW"_s);
        QCOMPARE(masks(bans), (QStringList{u"*!*@new.example"_s, u"*!*@newer.example"_s}));
        bans->setFilter(u"alice"_s); // who set it
        QCOMPARE(masks(bans), QStringList{u"*!*@new.example"_s});
        server->send(":alice!a@alice.example MODE #adirc -b+b *!*@new.example *!*@hidden.example");
        QTRY_VERIFY(bans->contains(u"*!*@hidden.example"_s));
        QCOMPARE(masks(bans), QStringList{u"*!*@hidden.example"_s});
        QCOMPARE(bans->count(), 3);
        bans->setFilter(QString());
        QCOMPARE(bans->rowCount(), 3);

        // Refused: not to the channel either
        MaskListModel *exceptions = b->maskList(u"e"_s);
        session->requestMaskList(b, u"e"_s);
        QTRY_VERIFY(server->sent("MODE #adirc +e"));
        server->send(":srv 482 adrien #adirc :You're not a channel operator");
        QTRY_COMPARE(exceptions->state(), MaskListModel::Refused);
        QCOMPARE(exceptions->error(), u"You're not a channel operator"_s);
        QVERIFY(!shown(u"not a channel operator"_s));
        // Another refusal, of something else: shown
        server->send(":srv 482 adrien #adirc :You're still not a channel operator");
        QTRY_VERIFY(shown(u"still not a channel operator"_s));

        // An empty list
        MaskListModel *invites = b->maskList(u"I"_s);
        session->requestMaskList(b, u"I"_s);
        QTRY_VERIFY(server->sent("MODE #adirc +I"));
        server->send(":srv 347 adrien #adirc :End of Channel Invite List");
        QTRY_COMPARE(invites->state(), MaskListModel::Loaded);
        QCOMPARE(invites->count(), 0);

        // Not a list of this network
        session->requestMaskList(b, u"q"_s);
        session->requestMaskList(b, u"k"_s);

        // Asked by the user (/mode +b): shown, and the list follows
        session->sendInput(b, u"/mode +b"_s);
        QTRY_COMPARE(server->count("MODE #adirc +b"), 2);
        server->send(":srv 367 adrien #adirc *!*@typed.example carol 1765000000");
        server->send(":srv 368 adrien #adirc :End of channel ban list");
        QTRY_VERIFY(shown(u"End of channel ban list"_s));
        QVERIFY(shown(u"*!*@typed.example"_s));
        QCOMPARE(masks(bans), QStringList{u"*!*@typed.example"_s});
        QVERIFY(!server->sent("MODE #adirc +q"));
        QVERIFY(!server->sent("MODE #adirc +k"));

        // Out of the channel: no longer known, asked again once back
        session->requestMaskList(b, u"e"_s);
        QTRY_COMPARE(server->count("MODE #adirc +e"), 2);
        server->send(":srv KICK #adirc adrien :bye");
        QTRY_VERIFY(!b->isActive());
        QCOMPARE(bans->state(), MaskListModel::Unknown);
        QCOMPARE(bans->count(), 0);
        QCOMPARE(exceptions->state(), MaskListModel::Unknown);
        server->send(":adrien!u@adrien.example JOIN #adirc");
        QTRY_VERIFY(b->isActive());
        session->requestMaskList(b, u"e"_s);
        QTRY_COMPARE(server->count("MODE #adirc +e"), 3);
        // The connection lost
        session->connection()->close();
        QTRY_VERIFY(!session->isConnected());
        QCOMPARE(exceptions->state(), MaskListModel::Unknown);
    }

    // /channel opens the window of a channel
    // What a conversation notifies: its unread lines counted as it is set,
    // and the level kept for when it is open again
    void notifyLevels()
    {
        join();
        Buffer *b = channel();
        QSignalSpy levels(session, &IrcSession::notifyLevelsChanged);

        server->send(":alice!a@alice.example PRIVMSG #adirc :hello");
        server->send(":alice!a@alice.example PRIVMSG #adirc :adrien: look");
        QTRY_COMPARE(b->allUnreadCount(), 2);
        QCOMPARE(b->unreadCount(), 2);
        QCOMPARE(b->highlightCount(), 1);
        QCOMPARE(b->mentionCount(), 1); // left to the settings: the mention

        // All its messages are for the user
        session->setNotifyLevel(b, Buffer::NotifyAll);
        QCOMPARE(b->notifyLevel(), Buffer::NotifyAll);
        QCOMPARE(b->mentionCount(), 2);
        QCOMPARE(levels.count(), 1);
        QCOMPARE(session->config().notifyLevels.value(u"#adirc"_s), Buffer::NotifyAll);

        // Muted: nothing counts, in the session's total neither
        session->setNotifyLevel(b, Buffer::NotifyNothing);
        server->send(":bob!b@bob.example PRIVMSG #adirc :adrien: and now?");
        QTRY_COMPARE(b->allUnreadCount(), 3);
        QCOMPARE(b->unreadCount(), 0);
        QCOMPARE(b->mentionCount(), 0);
        QVERIFY(!b->mention());
        QCOMPARE(b->highlightCount(), 2);
        QCOMPARE(session->unreadCount(), session->serverBuffer()->unreadCount());

        // Back to the settings: what came meanwhile shows again
        session->setNotifyLevel(b, Buffer::NotifyDefault);
        QCOMPARE(b->unreadCount(), 3);
        QCOMPARE(b->mentionCount(), 2);
        QVERIFY(!session->config().notifyLevels.contains(u"#adirc"_s));
        QCOMPARE(levels.count(), 3);
        session->setNotifyLevel(b, Buffer::NotifyDefault);
        QCOMPARE(levels.count(), 3);

        // A private conversation, its mentions only
        server->send(":Carol!c@carol.example PRIVMSG adrien :hi there");
        QTRY_VERIFY(session->findBuffer(u"carol"_s));
        Buffer *carol = session->findBuffer(u"carol"_s);
        QCOMPARE(carol->mentionCount(), 1); // a private message is for the user
        session->setNotifyLevel(carol, Buffer::NotifyMentions);
        QCOMPARE(carol->mentionCount(), 0);
        server->send(":Carol!c@carol.example PRIVMSG adrien :adrien, are you there?");
        QTRY_COMPARE(carol->unreadCount(), 2);
        QCOMPARE(carol->mentionCount(), 1);
        QCOMPARE(session->config().notifyLevels.value(u"carol"_s), Buffer::NotifyMentions);

        // Closed, then open again: as it was set
        QPointer<Buffer> closed = carol;
        session->closeBuffer(carol);
        QTRY_VERIFY(!closed);
        server->send(":Carol!c@carol.example PRIVMSG adrien :back");
        QTRY_VERIFY(session->findBuffer(u"carol"_s));
        QCOMPARE(session->findBuffer(u"carol"_s)->notifyLevel(), Buffer::NotifyMentions);

        // The server console has no level of its own
        session->setNotifyLevel(session->serverBuffer(), Buffer::NotifyNothing);
        QCOMPARE(session->serverBuffer()->notifyLevel(), Buffer::NotifyDefault);

        // From the settings (Servers and channels keeps them)
        ServerConfig config = session->config();
        config.notifyLevels.insert(u"#adirc"_s, Buffer::NotifyNothing);
        session->applyConfig(config);
        QCOMPARE(b->notifyLevel(), Buffer::NotifyNothing);
        QCOMPARE(b->unreadCount(), 0);

        // As the settings write them, and read them
        QCOMPARE(IrcSession::formatNotifyLevels(session->config().notifyLevels),
                 (QStringList{u"#adirc:none"_s, u"carol:mentions"_s}));
        const auto read = IrcSession::parseNotifyLevels({u"#Linux:none"_s, u" bob : all "_s, u"carol:mentions"_s,
                                                         u"#bad:loud"_s, u"nolevel"_s, u":none"_s,
                                                         u"two words:all"_s});
        QCOMPARE(read.size(), 3);
        QCOMPARE(read.value(u"#linux"_s), Buffer::NotifyNothing);
        QCOMPARE(read.value(u"bob"_s), Buffer::NotifyAll);
        QCOMPARE(read.value(u"carol"_s), Buffer::NotifyMentions);
        QCOMPARE(IrcSession::formatNotifyLevels(read),
                 (QStringList{u"#linux:none"_s, u"bob:all"_s, u"carol:mentions"_s}));
    }

    // The departures of a netsplit in one line per channel, once they stop
    // coming, and their return likewise
    void netsplit()
    {
        join();
        Buffer *b = channel();
        const auto lastKind = [](const Buffer *buffer) {
            const MessageModel *model = buffer->messages();
            return model->data(model->index(model->rowCount() - 1), MessageModel::KindRole).toInt();
        };
        for (const char *who : {"carol", "dave", "erin", "frank"})
            server->send(QByteArray(":") + who + "!" + who + "@x.example JOIN #adirc");
        server->send(":adrien!u@adrien.example JOIN #second");
        server->send(":srv 353 adrien = #second :adrien carol dave zed");
        server->send(":srv 366 adrien #second :End of /NAMES list.");
        server->send(":dave!dave@x.example PRIVMSG adrien :hi");
        QTRY_VERIFY(session->findBuffer(u"dave"_s));
        Buffer *second = session->findBuffer(u"#second"_s);
        QVERIFY(second);
        QCOMPARE(b->users()->count(), 7);
        QCOMPARE(second->users()->count(), 4);
        const qsizetype before = texts(b).size();
        const qsizetype secondBefore = texts(second).size();

        // Gone from the lists at once; an ordinary departure among them shows
        // at once, alone
        server->send(":carol!carol@x.example QUIT :irc.east.example hub.example.net");
        server->send(":dave!dave@x.example QUIT :irc.east.example hub.example.net");
        server->send(":alice!a@alice.example QUIT :Quit: bye");
        server->send(":erin!erin@x.example QUIT :irc.east.example hub.example.net");
        QTRY_COMPARE(b->users()->count(), 3);
        QCOMPARE(second->users()->count(), 2);
        QCOMPARE(texts(b).mid(before), QStringList{u"alice has quit (Quit: bye)"_s});
        QCOMPARE(texts(second).size(), secondBefore);
        // The private conversation has its own line
        QCOMPARE(texts(session->findBuffer(u"dave"_s)).last(), u"dave has quit (irc.east.example hub.example.net)"_s);
        // Then one line in each channel
        QTRY_COMPARE(texts(b).size(), before + 2);
        QCOMPARE(texts(b).last(), u"Netsplit (irc.east.example ↔ hub.example.net): carol, dave and erin have quit"_s);
        QCOMPARE(lastKind(b), int(MessageModel::Netsplit));
        QCOMPARE(texts(second).mid(secondBefore),
                 QStringList{u"Netsplit (irc.east.example ↔ hub.example.net): carol and dave have quit"_s});

        // Back: one line for those of the split, in the channels they were
        // in; anyone else's arrival as usual
        server->send(":carol!carol@x.example JOIN #adirc");
        server->send(":dave!dave@x.example JOIN #adirc");
        server->send(":zoe!zoe@x.example JOIN #adirc");
        server->send(":dave!dave@x.example JOIN #second");
        server->send(":erin!erin@x.example JOIN #second");
        server->send(":erin!erin@x.example JOIN #adirc");
        // The server gives their ranks back: shown after the line of their
        // return, someone's mode as usual
        server->send(":irc.east.example MODE #adirc +v dave");
        server->send(":bob!b@bob.example MODE #adirc +m");
        QTRY_COMPARE(texts(b).last(), u"bob sets mode +m"_s);
        QCOMPARE(b->users()->count(), 7);
        QCOMPARE(second->users()->count(), 4);
        QCOMPARE(texts(b).at(texts(b).size() - 2), u"zoe (zoe@x.example) has joined"_s);
        QCOMPARE(texts(second).last(), u"erin (erin@x.example) has joined"_s);
        QTRY_COMPARE(texts(b).last(), u"irc.east.example sets mode +v dave"_s);
        QCOMPARE(texts(b).at(texts(b).size() - 2),
                 u"Netsplit over (irc.east.example ↔ hub.example.net): carol, dave and erin are back"_s);
        QCOMPARE(texts(second).last(), u"Netsplit over (irc.east.example ↔ hub.example.net): dave is back"_s);
        QCOMPARE(lastKind(second), int(MessageModel::Netjoin));
        // Back in all their channels: a later arrival is an ordinary one
        server->send(":carol!carol@x.example PART #adirc");
        server->send(":carol!carol@x.example JOIN #adirc");
        QTRY_COMPARE(texts(b).last(), u"carol (carol@x.example) has joined"_s);

        // An IRCv3 batch tells the servers, whatever the reasons, and its end
        // shows the line without waiting
        server->send(":srv BATCH +s1 netsplit irc.west.example hub.example.net");
        server->send("@batch=s1 :carol!carol@x.example QUIT :Remote host closed the connection");
        server->send("@batch=s1 :bob!b@bob.example QUIT :irc.west.example hub.example.net");
        server->send(":srv BATCH -s1");
        QTRY_COMPARE_WITH_TIMEOUT(texts(b).last(),
                                  u"Netsplit (irc.west.example ↔ hub.example.net): carol and bob have quit"_s, 1000);
        server->send(":srv BATCH +j1 netjoin irc.west.example hub.example.net");
        server->send("@batch=j1 :bob!b@bob.example JOIN #adirc");
        server->send("@batch=j1 :carol!carol@x.example JOIN #adirc");
        server->send(":srv BATCH -j1");
        QTRY_COMPARE_WITH_TIMEOUT(texts(b).last(),
                                  u"Netsplit over (irc.west.example ↔ hub.example.net): bob and carol are back"_s, 1000);
        QCOMPARE(b->users()->count(), 7);

        // Disconnected meanwhile: the line comes before
        server->send(":frank!frank@x.example QUIT :*.net *.split");
        QTRY_COMPARE(b->users()->count(), 6);
        session->connection()->close();
        QTRY_VERIFY(!b->isActive());
        const QStringList lines = texts(b);
        QCOMPARE(lines.at(lines.size() - 2), u"Netsplit (*.net ↔ *.split): frank has quit"_s);
        QCOMPARE(lines.last(), u"Disconnected"_s);

        // Many at once: the first twelve, and how many others
        QStringList many;
        for (int i = 1; i <= 20; ++i)
            many << u"u"_s + QString::number(i).rightJustified(2, u'0');
        const Netsplit split{u"a.example"_s, u"b.example"_s};
        QCOMPARE(IrcSession::splitText(false, split, many),
                 u"Netsplit (a.example ↔ b.example): u01, u02, u03, u04, u05, u06, u07, u08, u09, u10, u11, u12 "
                 "and 8 others have quit"_s);
        QCOMPARE(IrcSession::splitText(true, split, many.first(15)),
                 u"Netsplit over (a.example ↔ b.example): u01, u02, u03, u04, u05, u06, u07, u08, u09, u10, u11, "
                 "u12, u13, u14 and u15 are back"_s);
        QCOMPARE(IrcSession::splitText(false, split, {u"solo"_s}), u"Netsplit (a.example ↔ b.example): solo has quit"_s);
    }

    void channelCommand()
    {
        join(false);
        QSignalSpy requested(session, &IrcSession::channelSettingsRequested);
        session->sendInput(channel(), u"/channel"_s);
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(0).value<Buffer *>(), channel());
        session->sendInput(session->serverBuffer(), u"/channel #ADIRC"_s);
        QCOMPARE(requested.count(), 2);
        QCOMPARE(requested.at(1).at(0).value<Buffer *>(), channel());
        session->sendInput(session->serverBuffer(), u"/channel"_s);
        session->sendInput(session->serverBuffer(), u"/channel #elsewhere"_s);
        QCOMPARE(requested.count(), 2);
        QVERIFY(texts(session->serverBuffer()).last().contains(u"/channel [#channel]"_s));
    }

    // Another proxy, or none: to be connected again; its password comes
    // with the other secrets
    void proxyChange()
    {
        join();
        using Proxy = IrcConnection::Settings::Proxy;
        ServerConfig config = session->config();
        QVERIFY(!session->applyConfig(config));
        config.connection.proxy = {Proxy::Socks5, u"127.0.0.1"_s, 9050, {}, {}};
        QVERIFY(session->applyConfig(config));
        QCOMPARE(session->config().connection.proxy, config.connection.proxy);
        QVERIFY(!session->applyConfig(config));

        session->setSecrets({}, {}, {}, u"proxy pass"_s);
        QCOMPARE(session->connection()->settings().proxy.password, u"proxy pass"_s);
        config = session->config();
        config.connection.proxy.type = Proxy::Http;
        QVERIFY(session->applyConfig(config));
        config.connection.proxy = {};
        QVERIFY(session->applyConfig(config));
        QVERIFY(!session->connection()->settings().proxy.isUsed());
    }

    // draft/read-marker: a channel read on another device of the user
    void readMarkerOfAChannel()
    {
        join(true, "draft/read-marker server-time");
        QVERIFY(server->lineStarting("CAP REQ ").contains(u"draft/read-marker"_s));
        Buffer *b = channel();
        b->setCurrent(true);
        b->setCurrent(false); // left: what comes is new
        server->send("@time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :one");
        server->send("@time=2026-01-01T10:01:00.000Z :alice!a@alice.example PRIVMSG #adirc :adrien: two");
        server->send("@time=2026-01-01T10:02:00.000Z :alice!a@alice.example PRIVMSG #adirc :three");
        QTRY_COMPARE(b->unreadCount(), 3);
        QCOMPARE(b->highlightCount(), 1);
        const MessageModel *m = b->messages();
        QCOMPARE(m->newLines(), 3);

        // Read up to the mention on the phone
        QSignalSpy elsewhere(session, &IrcSession::readElsewhere);
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:01:00.000Z");
        QTRY_COMPARE(b->unreadCount(), 1);
        QCOMPARE(b->highlightCount(), 0);
        QCOMPARE(b->readMarker(), QDateTime(QDate(2026, 1, 1), QTime(10, 1), QTimeZone::UTC));
        QCOMPARE(elsewhere.count(), 1);
        QCOMPARE(elsewhere.at(0).at(0).value<Buffer *>(), b);
        QCOMPARE(m->data(m->index(m->markerRow() + 1), MessageModel::TextRole).toString(), u"three"_s);
        QCOMPARE(m->newLines(), 1);

        // Older, the same, or none known: nothing changes
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T09:00:00.000Z");
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:01:00.000Z");
        server->send(":srv MARKREAD #adirc *");
        server->send(":srv MARKREAD #adirc timestamp=nonsense");
        server->send(":srv FAIL MARKREAD INTERNAL_ERROR #adirc :The read timestamp could not be set");
        // All read: no line until something new comes
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:02:00.000Z");
        QTRY_COMPARE(b->unreadCount(), 0);
        QCOMPARE(m->markerRow(), -1);
        QCOMPARE(elsewhere.count(), 2);
        // Neither shown nor logged
        QVERIFY(!shown(u"MARKREAD"_s));
        QVERIFY(!shown(u"timestamp"_s));

        server->send("@time=2026-01-01T10:03:00.000Z :alice!a@alice.example PRIVMSG #adirc :four");
        QTRY_COMPARE(b->unreadCount(), 1);
        QCOMPARE(m->data(m->index(m->markerRow() + 1), MessageModel::TextRole).toString(), u"four"_s);
    }

    // The server's history of a channel, read in part on another device:
    // only the rest is unread
    void readMarkerAndHistory()
    {
        join(true, "draft/read-marker server-time batch draft/chathistory");
        QTRY_VERIFY(!server->lineStarting("CHATHISTORY LATEST #adirc").isEmpty());
        Buffer *b = channel();
        b->setCurrent(true);
        b->setCurrent(false);
        // As soju sends it when the channel is joined
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:01:00.000Z");
        server->send(":srv BATCH +h chathistory #adirc");
        server->send("@batch=h;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :one");
        server->send("@batch=h;time=2026-01-01T10:01:00.000Z :alice!a@alice.example PRIVMSG #adirc :adrien: two");
        server->send("@batch=h;time=2026-01-01T10:02:00.000Z :bob!b@bob.example PRIVMSG #adirc :three");
        server->send(":srv BATCH -h");
        QTRY_VERIFY(texts(b).contains(u"three"_s));
        QCOMPARE(b->unreadCount(), 1);
        QCOMPARE(b->highlightCount(), 0);
        const MessageModel *m = b->messages();
        QCOMPARE(m->data(m->index(m->markerRow() + 1), MessageModel::TextRole).toString(), u"three"_s);
        QCOMPARE(m->newLines(), 1);
    }

    // A private conversation: its read marker asked for once, before its
    // history, as the server sends only those of the channels
    void readMarkerOfAPrivateConversation()
    {
        join(true, "draft/read-marker server-time batch draft/chathistory");
        QTRY_VERIFY(server->lineStarting("CHATHISTORY TARGETS").startsWith(u"CHATHISTORY TARGETS timestamp="_s));

        // Someone with something new since the last connection
        server->send(":srv BATCH +t draft/chathistory-targets");
        server->send("@batch=t :srv CHATHISTORY TARGETS carol 2026-01-01T10:05:00.000Z");
        server->send(":srv BATCH -t");
        QTRY_VERIFY(!server->lineStarting("CHATHISTORY LATEST carol").isEmpty());
        const qsizetype asked = server->lines.indexOf(u"MARKREAD carol"_s);
        QVERIFY(asked >= 0);
        QVERIFY(asked < server->lines.indexOf(server->lineStarting("CHATHISTORY LATEST carol")));
        server->send(":srv MARKREAD carol timestamp=2026-01-01T10:00:00.000Z");
        server->send(":srv BATCH +h chathistory carol");
        server->send("@batch=h;time=2026-01-01T10:00:00.000Z :carol!c@carol.example PRIVMSG adrien :read already");
        server->send("@batch=h;time=2026-01-01T10:05:00.000Z :carol!c@carol.example PRIVMSG adrien :not yet");
        server->send(":srv BATCH -h");
        QTRY_VERIFY(session->findBuffer(u"carol"_s));
        Buffer *carol = session->findBuffer(u"carol"_s);
        QTRY_VERIFY(texts(carol).contains(u"not yet"_s));
        QCOMPARE(carol->unreadCount(), 1);
        QCOMPARE(carol->readMarker(), QDateTime(QDate(2026, 1, 1), QTime(10, 0), QTimeZone::UTC));

        // Opened by a message: asked for when it opens, once
        server->send("@time=2026-01-01T11:00:00.000Z :dave!d@dave.example PRIVMSG adrien :hi");
        QTRY_VERIFY(server->sent("MARKREAD dave"));
        server->send(":srv MARKREAD dave timestamp=2026-01-01T11:00:00.000Z");
        Buffer *dave = session->findBuffer(u"dave"_s);
        QVERIFY(dave);
        QTRY_COMPARE(dave->unreadCount(), 0);
        QCOMPARE(server->count("MARKREAD carol"), 1);
        QCOMPARE(server->count("MARKREAD dave"), 1);
        // Never for a direct chat (DCC), which the server does not know
        session->markRead(session->findBuffer(u"=dave"_s));
    }

    // Read here: the server is told, once for each message
    void markRead()
    {
        join(true, "draft/read-marker server-time echo-message");
        Buffer *b = channel();
        server->send("@time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :hello");
        QTRY_VERIFY(texts(b).contains(u"hello"_s));
        session->markRead(b);
        QTRY_VERIFY(server->sent("MARKREAD #adirc timestamp=2026-01-01T10:00:00.000Z"));
        QCOMPARE(b->readMarker(), QDateTime(QDate(2026, 1, 1), QTime(10, 0), QTimeZone::UTC));

        // Not again, nor for the console; ours coming back is not news
        QSignalSpy elsewhere(session, &IrcSession::readElsewhere);
        session->markRead(b);
        session->markRead(session->serverBuffer());
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:00:00.000Z");
        // Ours, as it comes back
        server->send("@time=2026-01-01T10:05:00.000Z :adrien!u@adrien.example PRIVMSG #adirc :and mine");
        QTRY_VERIFY(texts(b).contains(u"and mine"_s));
        session->markRead(b);
        QTRY_VERIFY(server->sent("MARKREAD #adirc timestamp=2026-01-01T10:05:00.000Z"));
        QCOMPARE(server->count("MARKREAD #adirc timestamp=2026-01-01T10:00:00.000Z"), 1);
        QCOMPARE(server->lineStarting("MARKREAD :"), QString());
        QCOMPARE(elsewhere.count(), 0);

        // Read further elsewhere meanwhile: nothing to tell
        server->send(":srv MARKREAD #adirc timestamp=2026-01-01T10:10:00.000Z");
        QTRY_COMPARE(elsewhere.count(), 1);
        session->markRead(b);
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QCOMPARE(server->lines.filter(u"MARKREAD #adirc timestamp="_s).size(), 2);
    }

    // A server without them: never asked nor told
    void noReadMarkers()
    {
        join(true, "server-time");
        Buffer *b = channel();
        server->send("@time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :hello");
        server->send("@time=2026-01-01T10:01:00.000Z :carol!c@carol.example PRIVMSG adrien :hi");
        QTRY_VERIFY(session->findBuffer(u"carol"_s));
        session->markRead(b);
        session->markRead(session->findBuffer(u"carol"_s));
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QCOMPARE(server->lineStarting("MARKREAD"), QString());
    }

    // The reactions to a message, as the view shows them: "👍 bob, carol"
    static QStringList reactionsOf(const Buffer *buffer, const QString &msgid)
    {
        QStringList out;
        const MessageModel *m = buffer->messages();
        for (const QVariant &v : m->data(m->index(m->rowOf(msgid)), MessageModel::ReactionsRole).toList()) {
            const QVariantMap r = v.toMap();
            out << r.value(u"emoji"_s).toString() + u' ' + r.value(u"nicks"_s).toString()
                       + (r.value(u"mine"_s).toBool() ? u" (mine)"_s : QString());
        }
        return out;
    }

    // IRCv3: answers (+reply, +draft/reply) and reactions (TAGMSG +draft/react)
    void repliesAndReactions()
    {
        join(true, "message-tags echo-message server-time");
        QTRY_VERIFY(session->canReply());
        QVERIFY(session->canReact());
        Buffer *b = channel();
        b->setCurrent(true);
        b->setCurrent(false);
        const MessageModel *m = b->messages();
        server->send("@msgid=a1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :who wants tea?");
        server->send("@msgid=b1;+draft/reply=a1;time=2026-01-01T10:01:00.000Z :bob!b@bob.example PRIVMSG #adirc :me!");
        server->send("@msgid=s1;time=2026-01-01T10:02:00.000Z :adrien!u@adrien.example PRIVMSG #adirc :me too");
        // An answer to one of ours: for the user
        server->send("@msgid=c1;+reply=s1;time=2026-01-01T10:03:00.000Z :carol!c@carol.example PRIVMSG #adirc :good");
        QTRY_VERIFY(texts(b).contains(u"good"_s));
        const auto role = [m](const QString &msgid, int role) { return m->data(m->index(m->rowOf(msgid)), role); };
        QCOMPARE(role(u"b1"_s, MessageModel::ReplyToRole).toString(), u"a1"_s);
        QCOMPARE(role(u"b1"_s, MessageModel::ReplySenderRole).toString(), u"alice"_s);
        QCOMPARE(role(u"b1"_s, MessageModel::ReplyTextRole).toString(), u"who wants tea?"_s);
        QVERIFY(!role(u"b1"_s, MessageModel::HighlightRole).toBool());
        QCOMPARE(role(u"c1"_s, MessageModel::ReplySenderRole).toString(), u"adrien"_s);
        QVERIFY(role(u"c1"_s, MessageModel::HighlightRole).toBool());
        QCOMPARE(b->highlightCount(), 1);
        QVERIFY(role(u"s1"_s, MessageModel::SelfRole).toBool());

        // Reactions: never a line of their own
        const int lines = m->count();
        server->send("@+reply=a1;+draft/react=👍 :bob!b@bob.example TAGMSG #adirc");
        server->send("@+draft/reply=a1;+react=🎉 :carol!c@carol.example TAGMSG #adirc"); // the names of before
        server->send("@+reply=a1;+draft/react=👍 :carol!c@carol.example TAGMSG @#adirc");
        QTRY_COMPARE(reactionsOf(b, u"a1"_s), (QStringList{u"👍 bob, carol"_s, u"🎉 carol"_s}));
        server->send("@+reply=a1;+draft/unreact=🎉 :carol!c@carol.example TAGMSG #adirc");
        QTRY_COMPARE(reactionsOf(b, u"a1"_s), QStringList{u"👍 bob, carol"_s});
        // Not reactions: both, neither, to no message, to one not here
        server->send("@+reply=a1;+draft/react=😮;+draft/unreact=😮 :bob!b@bob.example TAGMSG #adirc");
        server->send("@+reply=a1 :bob!b@bob.example TAGMSG #adirc");
        server->send("@+draft/react=😮 :bob!b@bob.example TAGMSG #adirc");
        server->send("@+reply=zz;+draft/react=😮 :bob!b@bob.example TAGMSG #adirc");
        server->send("@+typing=active :bob!b@bob.example TAGMSG #adirc");
        // Ours, as it comes back
        server->send("@+reply=b1;+draft/react=❤️ :adrien!u@adrien.example TAGMSG #adirc");
        QTRY_COMPARE(reactionsOf(b, u"b1"_s), QStringList{u"❤️ adrien (mine)"_s});
        QCOMPARE(reactionsOf(b, u"a1"_s), QStringList{u"👍 bob, carol"_s});
        QCOMPARE(m->count(), lines);
        QCOMPARE(b->unreadCount(), 3);
        QVERIFY(!shown(u"TAGMSG"_s));

        // The ignored; a private conversation not open: none opened for it
        session->addIgnores({u"spammer!*@*"_s});
        server->send("@+reply=a1;+draft/react=💩 :spammer!s@spam.example TAGMSG #adirc");
        server->send("@+reply=p1;+draft/react=👍 :dave!d@dave.example TAGMSG adrien");
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QVERIFY(!session->findBuffer(u"dave"_s));
        server->send("@msgid=d1 :dave!d@dave.example PRIVMSG adrien :hi there");
        QTRY_VERIFY(session->findBuffer(u"dave"_s));
        server->send("@+reply=d1;+draft/react=👋 :dave!d@dave.example TAGMSG adrien");
        server->send("@+reply=d1;+draft/react=🙂 :adrien!u@adrien.example TAGMSG dave");
        QTRY_COMPARE(reactionsOf(session->findBuffer(u"dave"_s), u"d1"_s), (QStringList{u"👋 dave"_s, u"🙂 adrien (mine)"_s}));
        QCOMPARE(reactionsOf(b, u"a1"_s), QStringList{u"👍 bob, carol"_s});
        QCOMPARE(session->buffers().size(), 2); // #adirc, dave
    }

    // The server's history: answers among its lines, to the user's too
    void repliesInHistory()
    {
        join(true, "message-tags server-time batch draft/chathistory");
        QTRY_VERIFY(!server->lineStarting("CHATHISTORY LATEST #adirc").isEmpty());
        Buffer *b = channel();
        server->send(":srv BATCH +h chathistory #adirc");
        server->send("@batch=h;msgid=o1;time=2026-01-01T10:00:00.000Z :adrien!u@adrien.example PRIVMSG #adirc :mine");
        server->send("@batch=h;msgid=o2;+reply=o1;time=2026-01-01T10:01:00.000Z :bob!b@bob.example PRIVMSG #adirc :yes");
        server->send("@batch=h;msgid=o3;+draft/reply=o2;time=2026-01-01T10:02:00.000Z :carol!c@carol.example "
                     "PRIVMSG #adirc :\x01" "ACTION agrees\x01");
        server->send(":srv BATCH -h");
        QTRY_VERIFY(texts(b).contains(u"agrees"_s));
        const MessageModel *m = b->messages();
        const auto role = [m](const QString &msgid, int role) { return m->data(m->index(m->rowOf(msgid)), role); };
        QCOMPARE(role(u"o2"_s, MessageModel::ReplySenderRole).toString(), u"adrien"_s);
        QVERIFY(role(u"o2"_s, MessageModel::HighlightRole).toBool());
        QCOMPARE(role(u"o3"_s, MessageModel::ReplyToRole).toString(), u"o2"_s);
        QCOMPARE(role(u"o3"_s, MessageModel::ReplySenderRole).toString(), u"bob"_s);
        QVERIFY(!role(u"o3"_s, MessageModel::HighlightRole).toBool());
        QCOMPARE(role(u"o3"_s, MessageModel::KindRole).toInt(), int(MessageModel::Action));
    }

    // Writing an answer, reacting
    void sendReplyAndReaction()
    {
        join(true, "message-tags echo-message server-time");
        QTRY_VERIFY(session->canReact());
        Buffer *b = channel();
        server->send("@msgid=a1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :who \x02wants\x02 tea?");
        QTRY_VERIFY(b->messages()->message(u"a1"_s));

        QSignalSpy replyChanged(b, &Buffer::replyChanged);
        b->replyTo(u"zz"_s); // not here
        QVERIFY(b->replyMsgid().isEmpty());
        b->replyTo(u"a1"_s);
        QCOMPARE(b->replyMsgid(), u"a1"_s);
        QCOMPARE(b->replySender(), u"alice"_s);
        QCOMPARE(b->replyText(), u"who wants tea?"_s);
        QCOMPARE(replyChanged.count(), 1);
        // A command is not the answer
        session->sendInput(b, u"/topic Tea time"_s);
        QTRY_VERIFY(server->sent("TOPIC #adirc :Tea time"));
        QCOMPARE(b->replyMsgid(), u"a1"_s);

        // The first message only, its first part
        session->sendInput(b, QStringList(100, u"word"_s).join(u' ') + u"\nand more"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :and more"));
        const QStringList parts = server->lines.filter(u"PRIVMSG #adirc :word"_s);
        QCOMPARE(parts.size(), 2);
        QVERIFY(parts.at(0).startsWith(u"@+draft/reply=a1;+reply=a1 PRIVMSG #adirc :word word"_s));
        QVERIFY(parts.at(1).startsWith(u"PRIVMSG #adirc :word word"_s));
        QCOMPARE(server->lines.filter(u"reply"_s).size(), 1);
        QVERIFY(b->replyMsgid().isEmpty());
        QCOMPARE(replyChanged.count(), 2);
        // An action
        b->replyTo(u"a1"_s);
        session->sendInput(b, u"/me raises a hand"_s);
        QTRY_VERIFY(server->sent("@+draft/reply=a1;+reply=a1 PRIVMSG #adirc :\x01" "ACTION raises a hand\x01"));
        b->replyTo(u"a1"_s);
        b->cancelReply();
        QVERIFY(b->replyMsgid().isEmpty());
        session->sendInput(b, u"never mind"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :never mind"));

        // Reacting: told, then as it comes back
        session->toggleReaction(b, u"a1"_s, u"👍"_s);
        QTRY_VERIFY(server->lines.contains(u"@+draft/react=👍;+draft/reply=a1;+reply=a1 TAGMSG #adirc"_s));
        QVERIFY(!b->messages()->hasOwnReaction(u"a1"_s, u"👍"_s));
        server->send("@msgid=t1;+draft/react=👍;+draft/reply=a1;+reply=a1 :adrien!u@adrien.example TAGMSG #adirc");
        QTRY_VERIFY(b->messages()->hasOwnReaction(u"a1"_s, u"👍"_s));
        // Again: taken back
        session->toggleReaction(b, u"a1"_s, u"👍"_s);
        QTRY_VERIFY(server->lines.contains(u"@+draft/reply=a1;+draft/unreact=👍;+reply=a1 TAGMSG #adirc"_s));
        server->send("@+draft/unreact=👍;+reply=a1 :adrien!u@adrien.example TAGMSG #adirc");
        QTRY_VERIFY(!b->messages()->hasOwnReaction(u"a1"_s, u"👍"_s));
        QCOMPARE(reactionsOf(b, u"a1"_s), QStringList());

        // Not to a message not here, nothing, the console, a channel left
        session->toggleReaction(b, u"zz"_s, u"👍"_s);
        session->toggleReaction(b, u"a1"_s, QString());
        session->toggleReaction(b, u"a1"_s, QString(MessageModel::MaxReactionLength + 1, u'x'));
        session->toggleReaction(session->serverBuffer(), u"a1"_s, u"👍"_s);
        session->toggleReaction(nullptr, u"a1"_s, u"👍"_s);
        server->send(":adrien!u@adrien.example PART #adirc");
        QTRY_VERIFY(!b->isActive());
        session->toggleReaction(b, u"a1"_s, u"🎉"_s);
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QCOMPARE(server->lines.filter(u"TAGMSG"_s).size(), 2);
    }

    // Without echo-message: ours are shown, reactions applied, at once
    void replyWithoutEcho()
    {
        join(true, "message-tags server-time");
        QTRY_VERIFY(session->canReact());
        Buffer *b = channel();
        server->send("@msgid=a1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :lunch?");
        QTRY_VERIFY(b->messages()->message(u"a1"_s));
        b->replyTo(u"a1"_s);
        session->sendInput(b, u"sure"_s);
        QTRY_VERIFY(server->sent("@+draft/reply=a1;+reply=a1 PRIVMSG #adirc sure"));
        const MessageModel *m = b->messages();
        const int row = m->rowCount() - 1;
        QCOMPARE(m->data(m->index(row), MessageModel::TextRole).toString(), u"sure"_s);
        QCOMPARE(m->data(m->index(row), MessageModel::ReplySenderRole).toString(), u"alice"_s);

        session->toggleReaction(b, u"a1"_s, u"🍕"_s);
        QVERIFY(b->messages()->hasOwnReaction(u"a1"_s, u"🍕"_s));
        QCOMPARE(reactionsOf(b, u"a1"_s), QStringList{u"🍕 adrien (mine)"_s});
        session->toggleReaction(b, u"a1"_s, u"🍕"_s);
        QCOMPARE(reactionsOf(b, u"a1"_s), QStringList());
        QTRY_VERIFY(server->lines.contains(u"@+draft/reply=a1;+draft/unreact=🍕;+reply=a1 TAGMSG #adirc"_s));
    }

    // What the server passes on: message-tags, and its CLIENTTAGDENY
    void clientTagDeny()
    {
        join(true, "message-tags");
        QTRY_VERIFY(session->canReply());
        QVERIFY(session->canReact());
        QSignalSpy changed(session, &IrcSession::tagsChanged);
        const auto deny = [this, &changed](const QByteArray &value) {
            const qsizetype before = changed.count();
            server->send(":srv 005 adrien CLIENTTAGDENY=" + value + " :are supported by this server");
            QTRY_VERIFY(changed.count() > before);
        };
        deny("*,-reply");
        QVERIFY(session->canReply());
        QVERIFY(!session->canReact());
        deny("typing,draft/react");
        QVERIFY(session->canReply());
        QVERIFY(!session->canReact());
        deny("*");
        QVERIFY(!session->canReply());
        QVERIFY(!session->canReact());
        deny("*,-draft/reply,-draft/react");
        QVERIFY(session->canReply());
        QVERIFY(session->canReact());
        deny("reply,draft/reply");
        QVERIFY(!session->canReply());
        server->send(":srv 005 adrien -CLIENTTAGDENY :are supported by this server");
        QTRY_VERIFY(session->canReply());
        QVERIFY(session->canReact());
        server->send(":srv ERROR :Closing link");
        session->connection()->close();
        QTRY_VERIFY(!session->isConnected());
        QVERIFY(!session->canReply());
    }

    // A server without message-tags: no tags at all
    void noMessageTags()
    {
        join(true, "server-time echo-message");
        Buffer *b = channel();
        server->send("@msgid=a1 :alice!a@alice.example PRIVMSG #adirc :hello");
        QTRY_VERIFY(b->messages()->message(u"a1"_s));
        QVERIFY(!session->canReply());
        QVERIFY(!session->canReact());
        b->replyTo(u"a1"_s);
        session->sendInput(b, u"hi"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc hi"));
        QVERIFY(b->replyMsgid().isEmpty());
        session->toggleReaction(b, u"a1"_s, u"👍"_s);
        session->noteInput(b, u"typing"_s);
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QCOMPARE(server->lines.filter(u"@"_s), QStringList());
    }

    // IRCv3 typing: who is writing where, until their message, "done",
    // their leaving, or the time of "active" runs out
    void typingReceived()
    {
        join(true, "message-tags echo-message server-time");
        Buffer *b = channel();
        QSignalSpy changed(b, &Buffer::typingChanged);
        server->send("@+typing=active :alice!a@alice.example TAGMSG #adirc");
        server->send("@+typing=active :bob!b@bob.example TAGMSG @#adirc");
        // Ours, as the server sends it back; a value it does not know
        server->send("@+typing=active :adrien!u@adrien.example TAGMSG #adirc");
        server->send("@+typing=thinking :carol!c@carol.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), (QStringList{u"alice"_s, u"bob"_s}));
        QCOMPARE(changed.count(), 2);

        // Their message ends it; "paused" and "done" too
        server->send(":alice!a@alice.example PRIVMSG #adirc :hello");
        QTRY_COMPARE(b->typing(), QStringList{u"bob"_s});
        server->send("@+typing=paused :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList());
        server->send("@+typing=active :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList{u"bob"_s});
        server->send("@+typing=done :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList());
        // A reaction of theirs is a message too
        server->send("@+typing=active :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList{u"bob"_s});
        server->send("@+reply=zz;+draft/react=👍 :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList());

        // A new nick, leaving, quitting, kicked
        server->send("@+typing=active :bob!b@bob.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList{u"bob"_s});
        server->send(":bob!b@bob.example NICK robert");
        QTRY_COMPARE(b->typing(), QStringList{u"robert"_s});
        server->send(":robert!b@bob.example PART #adirc");
        QTRY_COMPARE(b->typing(), QStringList());
        server->send(":carol!c@carol.example JOIN #adirc");
        server->send(":dave!d@dave.example JOIN #adirc");
        server->send("@+typing=active :carol!c@carol.example TAGMSG #adirc");
        server->send("@+typing=active :dave!d@dave.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), (QStringList{u"carol"_s, u"dave"_s}));
        server->send(":carol!c@carol.example QUIT :bye");
        server->send(":alice!a@alice.example KICK #adirc dave :no");
        QTRY_COMPARE(b->typing(), QStringList());

        // The ignored; a private conversation not open: none opened for it
        session->addIgnores({u"spammer!*@*"_s});
        server->send("@+typing=active :spammer!s@spam.example TAGMSG #adirc");
        server->send("@+typing=active :erin!e@erin.example TAGMSG adrien");
        sync("t1");
        QCOMPARE(b->typing(), QStringList());
        QVERIFY(!session->findBuffer(u"erin"_s));
        server->send(":erin!e@erin.example PRIVMSG adrien :hi");
        QTRY_VERIFY(session->findBuffer(u"erin"_s));
        Buffer *query = session->findBuffer(u"erin"_s);
        server->send("@+typing=active :erin!e@erin.example TAGMSG adrien");
        QTRY_COMPARE(query->typing(), QStringList{u"erin"_s});
        QVERIFY(b->typing().isEmpty());

        // "active" for 6 s
        server->send("@+typing=active :alice!a@alice.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList{u"alice"_s});
        QTest::qWait(4000);
        QCOMPARE(b->typing(), QStringList{u"alice"_s});
        QTRY_COMPARE_WITH_TIMEOUT(b->typing(), QStringList(), 4000);
        QCOMPARE(query->typing(), QStringList()); // erin's ran out too

        // Disconnected: nobody
        server->send("@+typing=active :alice!a@alice.example TAGMSG #adirc");
        QTRY_COMPARE(b->typing(), QStringList{u"alice"_s});
        server->send(":srv ERROR :Closing link");
        session->connection()->close();
        QTRY_VERIFY(!session->isConnected());
        QCOMPARE(b->typing(), QStringList());
    }

    // The user's typing: "active" at once, then at most every 3 s, nothing
    // after a message sent, "done" once cleared; never for a command, nor
    // to someone not known to be there
    void typingSent()
    {
        join(true, "message-tags echo-message server-time");
        Buffer *b = channel();
        const auto typingTo = [this](const char *target) {
            return server->lines.filter(QRegularExpression(u"^@\\+typing=\\w+ TAGMSG "_s + QLatin1String(target) + u'$'))
                .size();
        };
        // Commands, nothing, the console: nothing told
        session->noteInput(b, u"/join #other"_s);
        session->noteInput(b, u"  "_s);
        session->noteInput(b, u"/me"_s);
        session->noteInput(session->serverBuffer(), u"hello"_s);
        sync("t1");
        QCOMPARE(server->lines.filter(u"TAGMSG"_s), QStringList());

        session->noteInput(b, u"h"_s);
        QTRY_VERIFY(server->sent("@+typing=active TAGMSG #adirc"));
        session->noteInput(b, u"hello"_s);
        session->sendInput(b, u"hello"_s);
        session->noteInput(b, QString()); // emptied once sent: no "done"
        QTRY_VERIFY(server->sent("PRIVMSG #adirc hello"));
        sync("t2");
        QCOMPARE(typingTo("#adirc"), 1);

        // The next message: 3 s after the last notification; then cleared
        QElapsedTimer waited;
        waited.start();
        session->noteInput(b, u"/me waves"_s);
        QTRY_COMPARE_WITH_TIMEOUT(typingTo("#adirc"), 2, 5000);
        QVERIFY(waited.elapsed() > 2000);
        QCOMPARE(server->lines.filter(u"TAGMSG #adirc"_s).last(), u"@+typing=active TAGMSG #adirc"_s);
        session->noteInput(b, QString());
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("@+typing=done TAGMSG #adirc"), 5000);

        // Someone not known to be on the network: nothing; once in the
        // channel, told
        session->sendInput(b, u"/query frank"_s);
        QTRY_VERIFY(session->findBuffer(u"frank"_s));
        Buffer *query = session->findBuffer(u"frank"_s);
        session->noteInput(query, u"hi"_s);
        QTest::qWait(1000);
        sync("t3");
        QCOMPARE(typingTo("frank"), 0);
        server->send(":frank!f@frank.example JOIN #adirc");
        QTRY_VERIFY(channel()->users()->contains(u"frank"_s));
        session->noteInput(query, u"hi frank"_s);
        QTRY_VERIFY(server->sent("@+typing=active TAGMSG frank"));
        // The server refuses it: not shown, and no more of them there
        server->send(":srv 401 adrien frank :No such nick/channel");
        sync("t4");
        QVERIFY(!shown(u"No such nick"_s));
        QVERIFY(!texts(query).join(u' ').contains(u"No such nick"_s));
        QTest::qWait(3200);
        session->noteInput(query, u"hi frank!"_s);
        sync("t5");
        QCOMPARE(typingTo("frank"), 1);
        // A message: the errors are the user's again
        session->sendInput(query, u"hi"_s);
        QElapsedTimer afterMessage;
        afterMessage.start();
        QTRY_VERIFY(server->sent("PRIVMSG frank hi"));
        server->send(":srv 401 adrien frank :No such nick/channel");
        QTRY_VERIFY(texts(query).join(u' ').contains(u"No such nick"_s));
        // Writing again at once: told only a moment after the message (its
        // error comes first)
        session->noteInput(query, u"and"_s);
        QTRY_COMPARE_WITH_TIMEOUT(typingTo("frank"), 2, 5000);
        QVERIFY(afterMessage.elapsed() >= 1900);

        // Refused by the server's CLIENTTAGDENY
        server->send(":srv 005 adrien CLIENTTAGDENY=typing :are supported by this server");
        sync("t6");
        session->noteInput(b, u"still here"_s);
        QTest::qWait(1000);
        sync("t7");
        QCOMPARE(typingTo("#adirc"), 3);
    }

    // Away from the computer (AutoAway): the server told, its answers not
    // shown, our line in the members following; the user's own away stays;
    // told again on a new connection
    void autoAway()
    {
        join(true, "away-notify");
        session->setAutoAway(true, u"Gone for a walk"_s);
        QTRY_VERIFY(server->sent("AWAY :Gone for a walk"));
        QVERIFY(!session->isAway()); // until the server says so
        server->send(":srv 306 adrien :You have been marked as being away");
        QTRY_VERIFY(session->isAway());
        QCOMPARE(session->awayMessage(), u"Gone for a walk"_s);
        QVERIFY(channel()->users()->member(u"adrien"_s).value(u"away"_s).toBool());
        // The same again: nothing more
        session->setAutoAway(true, u"Gone for a walk"_s);
        session->setAutoAway(false, {});
        QTRY_VERIFY(server->sent("AWAY"));
        server->send(":srv 305 adrien :You are no longer marked as being away");
        QTRY_VERIFY(!session->isAway());
        QVERIFY(session->awayMessage().isEmpty());
        QVERIFY(!channel()->users()->member(u"adrien"_s).value(u"away"_s).toBool());
        sync("a1");
        QCOMPARE(server->count("AWAY :Gone for a walk"), 1);
        QVERIFY(!shown(u"marked as being away"_s));

        // The user's own: shown, and kept while adIRC finds them away and back
        session->sendInput(channel(), u"/away lunch"_s);
        QTRY_VERIFY(server->sent("AWAY lunch"));
        server->send(":srv 306 adrien :You have been marked as being away");
        QTRY_VERIFY(shown(u"You have been marked as being away"_s));
        QCOMPARE(session->awayMessage(), u"lunch"_s);
        session->setAutoAway(true, u"Gone for a walk"_s);
        session->setAutoAway(false, {});
        sync("a2");
        QCOMPARE(server->count("AWAY"), 1);
        QCOMPARE(server->count("AWAY :Gone for a walk"), 1);

        // A new connection: told again, without showing the answer
        server->send(":srv ERROR :Closing link");
        session->connection()->close();
        QTRY_VERIFY(!session->isConnected());
        QVERIFY(!session->isAway());
        session->connection()->open();
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_COMPARE(server->count("AWAY lunch"), 2);
        server->send(":srv 306 adrien :You have been marked as being away");
        QTRY_VERIFY(session->isAway());
        sync("a3");
        QCOMPARE(texts(session->serverBuffer()).filter(u"have been marked"_s).size(), 1);
        session->sendInput(session->serverBuffer(), u"/back"_s);
        QTRY_COMPARE(server->count("AWAY"), 2);
        server->send(":srv 305 adrien :You are no longer marked as being away");
        QTRY_VERIFY(shown(u"You are no longer marked as being away"_s));
        QVERIFY(!session->isAway());

        // Away from the computer while not connected: told once registered
        server->send(":srv ERROR :Closing link");
        session->connection()->close();
        QTRY_VERIFY(!session->isConnected());
        session->setAutoAway(true, u"Gone"_s);
        QTest::qWait(200);
        QVERIFY(!server->sent("AWAY Gone"));
        session->connection()->open();
        QTRY_COMPARE(server->count("NICK adrien"), 3);
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_VERIFY(server->sent("AWAY Gone"));
        server->send(":srv 306 adrien :You have been marked as being away");
        QTRY_VERIFY(session->isAway());
        session->setAutoAway(false, {});
        QTRY_COMPARE(server->count("AWAY"), 3);
        server->send(":srv 305 adrien :You are no longer marked as being away");
        QTRY_VERIFY(!session->isAway());
        sync("a4");
        QCOMPARE(texts(session->serverBuffer()).filter(u"have been marked"_s).size(), 1);
        QCOMPARE(texts(session->serverBuffer()).filter(u"no longer marked"_s).size(), 1);

        // /away without a message: the preferences' one, not "back"
        session->setDefaultAwayMessage(u"Out for lunch"_s);
        session->sendInput(session->serverBuffer(), u"/away"_s);
        QTRY_VERIFY(server->sent("AWAY :Out for lunch"));
        QCOMPARE(server->count("AWAY"), 3);
    }

    // Another conversation shown: "done" where the user was writing
    void typingLeft()
    {
        join(true, "message-tags");
        Buffer *b = channel();
        session->noteInput(b, u"so"_s);
        QTRY_VERIFY(server->sent("@+typing=active TAGMSG #adirc"));
        session->leaveInput(b);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("@+typing=done TAGMSG #adirc"), 5000);
        // Left before: nothing more
        session->noteInput(b, u"so what"_s);
        server->send(":adrien!u@adrien.example PART #adirc");
        QTRY_VERIFY(!b->isActive());
        QTest::qWait(3200);
        sync("t1");
        QCOMPARE(server->lines.filter(u"TAGMSG"_s).size(), 2);
    }

    // A moderated channel: only with a rank
    void typingModerated()
    {
        join(false, "message-tags");
        Buffer *b = channel();
        server->send(":alice!a@alice.example MODE #adirc +m");
        QTRY_VERIFY(b->modes().contains(u'm'));
        session->noteInput(b, u"hello?"_s);
        QTest::qWait(1000); // what the connection could not send at once would be sent by now
        sync("t1");
        QCOMPARE(server->lines.filter(u"TAGMSG"_s), QStringList());
        server->send(":alice!a@alice.example MODE #adirc +v adrien");
        QTRY_COMPARE(b->users()->member(u"adrien"_s).value(u"prefixes"_s).toString(), u"+"_s);
        session->noteInput(b, u"hello!"_s);
        QTRY_VERIFY(server->sent("@+typing=active TAGMSG #adirc"));
    }

    // QuakeNet: Q logs us in (the connect commands) before the channels are
    // joined, as those open to logged-in people only (+r) would refuse us
    void joinAfterLogin()
    {
        welcome({u"#adirc"_s, u"#secret"_s}, {u"/msg Q@CServe.quakenet.org AUTH adrien s3cret"_s});
        QTRY_VERIFY(server->sent("PRIVMSG Q@CServe.quakenet.org :AUTH adrien s3cret"));
        // Someone else, or Q to a channel: still waiting
        server->send(":alice!a@alice.example NOTICE adrien :hello");
        server->send(":Q!TheQBot@CServe.quakenet.org NOTICE #adirc :welcome");
        sync("a");
        QCOMPARE(joins(), 0);
        server->send(":Q!TheQBot@CServe.quakenet.org NOTICE adrien :You are now logged in as adrien.");
        QTRY_VERIFY(server->sent("JOIN #adirc,#secret"));
        server->send(":Q!TheQBot@CServe.quakenet.org NOTICE adrien :Remember: NO-ONE from QuakeNet will ever ask for your password.");
        sync("b");
        QCOMPARE(joins(), 1);
    }

    // NickServ speaks before the login is done ("This nickname is
    // registered"): the channels it refuses are joined at its next answer
    void answeredBeforeTheLogin()
    {
        welcome({u"#adirc"_s, u"#secret"_s}, {u"/msg NickServ IDENTIFY s3cret"_s});
        QTRY_VERIFY(server->sent("PRIVMSG NickServ :IDENTIFY s3cret"));
        server->send(":NickServ!NickServ@services. NOTICE adrien :This nickname is registered. Please choose a different nickname, or identify via /msg NickServ IDENTIFY <password>.");
        QTRY_VERIFY(server->sent("JOIN #adirc,#secret"));
        server->send(":adrien!u@adrien.example JOIN #adirc");
        server->send(":srv 477 adrien #secret :Cannot join channel (+r) - you need to be identified with services");
        sync("a");
        server->send(":NickServ!NickServ@services. NOTICE adrien :You are now identified for adrien.");
        QTRY_VERIFY(server->sent("JOIN #secret"));
        QCOMPARE(joins(), 2);
        // Its next words: nothing more to join
        server->send(":NickServ!NickServ@services. NOTICE adrien :Last login from: adrien!u@adrien.example");
        sync("b");
        QCOMPARE(joins(), 2);
    }

    // Connect commands without a login: the channels are joined at once
    void joinAtOnceWithoutLogin()
    {
        welcome({u"#adirc"_s}, {u"/mode adrien +x"_s, u"/msg NickServ INFO adrien"_s});
        QTRY_VERIFY(server->sent("MODE adrien +x"));
        QTRY_VERIFY(server->sent("JOIN #adirc"));
    }

    // $me in the commands on connect: our nick, as in mIRC's Perform
    // ("mode $me +x"); not in a longer word
    void meInConnectCommands()
    {
        welcome({}, {u"/mode $me +x"_s, u"MODE $ME +i"_s, u"msg $me hello $meow"_s});
        QTRY_VERIFY(server->sent("MODE adrien +x"));
        QTRY_VERIFY(server->sent("MODE adrien +i"));
        QTRY_VERIFY(server->sent("PRIVMSG adrien :hello $meow"));
    }

    // The service does not answer: the channels are joined after a few
    // seconds all the same. Its answer, late, brings those refused meanwhile.
    void joinWhenTheServiceIsSilent()
    {
        welcome({u"#adirc"_s, u"#secret"_s}, {u"/msg NickServ IDENTIFY s3cret"_s});
        QTRY_VERIFY(server->sent("PRIVMSG NickServ :IDENTIFY s3cret"));
        QTest::qWait(1000);
        QCOMPARE(joins(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("JOIN #adirc,#secret"), 8000);
        server->send(":adrien!u@adrien.example JOIN #adirc");
        server->send(":srv 353 adrien = #adirc :adrien @alice");
        server->send(":srv 366 adrien #adirc :End of /NAMES list.");
        server->send(":srv 477 adrien #Secret :Cannot join channel (+r) - you need to be identified with services");
        Buffer *secret = session->findBuffer(u"#secret"_s);
        QTRY_VERIFY(secret->joinError().contains(u"NickServ, Q, X"_s));
        QVERIFY(!secret->isActive());
        QCOMPARE(secret->users()->count(), 0);
        QCOMPARE(channel()->users()->count(), 2);

        server->send(":NickServ!NickServ@services. NOTICE adrien :You are now identified for adrien.");
        QTRY_VERIFY(server->sent("JOIN #secret"));
        server->send(":adrien!u@adrien.example JOIN #secret");
        server->send(":srv 353 adrien = #secret :adrien @bob carol");
        server->send(":srv 366 adrien #secret :End of /NAMES list.");
        QTRY_COMPARE(secret->users()->count(), 3);
        QVERIFY(secret->isActive());
        QVERIFY(secret->joinError().isEmpty());
        QCOMPARE(joins(), 2);
    }

    // Refused for want of a login (ircu: 477), then logged in by hand (a
    // message to X): joined again once X answered, and only then
    void refusedUntilLoggedIn()
    {
        welcome({u"#adirc"_s, u"#secret"_s});
        QTRY_VERIFY(server->sent("JOIN #adirc,#secret"));
        server->send(":adrien!u@adrien.example JOIN #adirc");
        server->send(":srv 353 adrien = #adirc :adrien alice");
        server->send(":srv 366 adrien #adirc :End of /NAMES list.");
        server->send(":srv 477 adrien #Secret :Cannot join channel (+r)");
        Buffer *secret = session->findBuffer(u"#secret"_s);
        QTRY_VERIFY(!secret->joinError().isEmpty());
        // Shown in the channel and the console, as before
        QVERIFY(texts(secret).last().contains(u"Cannot join channel (+r)"_s));
        QVERIFY(texts(session->serverBuffer()).last().contains(u"Cannot join channel (+r)"_s));

        // A login to a channel is none, the answer of another nobody's
        session->sendInput(channel(), u"login is down"_s);
        session->sendInput(session->serverBuffer(), u"/msg X@channels.undernet.org login adrien s3cret"_s);
        QTRY_VERIFY(server->sent("PRIVMSG X@channels.undernet.org :login adrien s3cret"));
        server->send(":alice!a@alice.example NOTICE adrien :I am not X");
        sync("a");
        QCOMPARE(joins(), 1);
        server->send(":X!cservice@undernet.org NOTICE adrien :AUTHENTICATION SUCCESSFUL as adrien!");
        QTRY_VERIFY(server->sent("JOIN #secret"));
        QCOMPARE(joins(), 2);
        // X@channels.undernet.org: the conversation with X, its answer there
        const Buffer *x = session->findBuffer(u"X"_s);
        QVERIFY(x && x->type() == Buffer::Query);
        QVERIFY(!session->findBuffer(u"X@channels.undernet.org"_s));
        QCOMPARE(texts(x).filter(u"login adrien"_s).size(), 1);
        QVERIFY(texts(x).last().contains(u"AUTHENTICATION SUCCESSFUL"_s));
        // @#channel (its operators): no conversation of its own changed
        session->sendInput(session->serverBuffer(), u"/msg @#adirc hi ops"_s);
        QTRY_VERIFY(server->sent("PRIVMSG @#adirc :hi ops"));
        QVERIFY(!session->findBuffer(QString()));
    }

    // The server says we are logged in (RPL_LOGGEDIN, or ircu's hidden host
    // once logged in with +x): the channels refused for want of it are
    // joined again; not those refused for something else, nor closed
    void refusedThenLoggedIn()
    {
        welcome({u"#secret"_s});
        QTRY_VERIFY(server->sent("JOIN #secret"));
        Buffer *secret = session->findBuffer(u"#secret"_s);
        server->send(":srv 477 adrien #secret :Cannot join channel (+r)");
        server->send(":srv 396 adrien adrien.users.quakenet.org :is now your hidden host");
        QTRY_COMPARE(server->count("JOIN #secret"), 2);

        server->send(":srv 477 adrien #secret :Cannot join channel (+r)");
        server->send(":srv 900 adrien adrien!u@adrien.example adrien :You are now logged in as adrien");
        QTRY_COMPARE(server->count("JOIN #secret"), 3);

        // Banned: why, not joined again
        server->send(":srv 474 adrien #secret :Cannot join channel (+b)");
        QTRY_VERIFY(secret->joinError().contains(u"banned"_s));
        server->send(":srv 900 adrien adrien!u@adrien.example adrien :You are now logged in as adrien");
        sync("a");
        QCOMPARE(server->count("JOIN #secret"), 3);
        server->send(":srv 471 adrien #secret :Cannot join channel (+l)");
        QTRY_VERIFY(secret->joinError().contains(u"full"_s));

        // A channel asked with /join, refused: joined once logged in
        session->sendInput(session->serverBuffer(), u"/join #other"_s);
        QTRY_VERIFY(server->sent("JOIN #other"));
        server->send(":srv 477 adrien #other :Cannot join channel (+r)");
        // A channel closed meanwhile: not
        server->send(":srv 477 adrien #secret :Cannot join channel (+r)");
        sync("b");
        session->closeBuffer(secret);
        server->send(":srv 396 adrien adrien.users.quakenet.org :is now your hidden host");
        QTRY_COMPARE(server->count("JOIN #other"), 2);
        QCOMPARE(server->count("JOIN #secret"), 3);
    }

    // The nick shown (next to the field): the one to connect with, changed
    // with /nick before connecting; then ours on the server, a fallback one
    // if it is taken; once disconnected, the one asked again
    void nickShown()
    {
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.autoReconnect = false;
        config.logKey = u"test"_s;
        session = new IrcSession(config, nullptr, this);
        QCOMPARE(session->nick(), u"adrien"_s);

        QSignalSpy changed(session, &IrcSession::nickChanged);
        session->sendInput(session->serverBuffer(), u"/nick adrien2"_s);
        QCOMPARE(session->nick(), u"adrien2"_s);
        QCOMPARE(changed.count(), 1);
        QVERIFY(texts(session->serverBuffer()).constLast().contains(u"adrien2"_s));

        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien2"));
        QCOMPARE(session->nick(), u"adrien2"_s);
        server->send(":srv 433 * adrien2 :Nickname is already in use");
        QTRY_VERIFY(server->sent("NICK adrien2_"));
        QCOMPARE(session->nick(), u"adrien2_"_s);
        server->send(":srv 001 adrien2_ :Welcome");
        server->send(":srv 376 adrien2_ :End of /MOTD command.");
        QTRY_VERIFY(session->isConnected());
        QCOMPARE(session->nick(), u"adrien2_"_s);

        changed.clear();
        session->connection()->close();
        QTRY_COMPARE(session->state(), int(IrcConnection::Disconnected));
        QCOMPARE(session->nick(), u"adrien2"_s);
        QCOMPARE(changed.count(), 1);
    }

    // A nick asked with /nick and refused: why, where it was asked (and once
    // in the console); taken, the nick shown
    void nickRefused()
    {
        join();
        QSignalSpy changed(session, &IrcSession::nickChanged);
        session->sendInput(channel(), u"/nick bob"_s);
        QTRY_VERIFY(server->sent("NICK bob"));
        server->send(":srv 433 adrien bob :Nickname is already in use");
        QTRY_VERIFY(texts(channel()).constLast().contains(u"bob"_s));
        QVERIFY(texts(channel()).constLast().contains(u"Nickname is already in use"_s));
        QCOMPARE(texts(session->serverBuffer()).filter(u"already in use"_s).size(), 1);
        QCOMPARE(session->nick(), u"adrien"_s);
        QCOMPARE(changed.count(), 0);

        // Not asked: not told in the channel
        server->send(":srv 433 adrien carol :Nickname is already in use");
        sync("a");
        QCOMPARE(texts(channel()).filter(u"already in use"_s).size(), 1);
        QCOMPARE(texts(session->serverBuffer()).filter(u"already in use"_s).size(), 2);

        session->sendInput(channel(), u"/nick adrien2"_s);
        QTRY_VERIFY(server->sent("NICK adrien2"));
        server->send(":adrien!u@adrien.example NICK adrien2");
        QTRY_COMPARE(session->nick(), u"adrien2"_s);
        QCOMPARE(changed.count(), 1);
        QVERIFY(!channel()->users()->member(u"adrien2"_s).isEmpty());
    }

    // IRCv3 standard replies (FAIL, WARN, NOTE): what they mean, in the
    // console, and also where the command was given, or in the channel they
    // are about
    void standardReplies()
    {
        join(true, "standard-replies");
        QVERIFY(session->connection()->hasCap(u"standard-replies"_s));
        const auto kinds = [](const Buffer *buffer) {
            QList<int> out;
            const MessageModel *model = buffer->messages();
            for (int row = 0; row < model->rowCount(); ++row)
                out << model->data(model->index(row), MessageModel::KindRole).toInt();
            return out;
        };
        const Buffer *console = session->serverBuffer();
        const qsizetype inChannel = texts(channel()).size();

        // From no command, or none given here: in the console only
        server->send(":srv NOTE * OPER_MESSAGE :Registering new accounts is disabled for now");
        server->send(":srv WARN * INVALID_UTF8 :Your message contained invalid UTF-8");
        server->send(":srv FAIL REHASH CONFIG_BAD :Could not reload config from disk");
        QTRY_COMPARE(lastText(console), u"Could not reload config from disk"_s);
        QCOMPARE(texts(console).mid(texts(console).size() - 3),
                 QStringList({u"Registering new accounts is disabled for now"_s,
                              u"Your message contained invalid UTF-8"_s, u"Could not reload config from disk"_s}));
        QCOMPARE(kinds(console).mid(kinds(console).size() - 3),
                 QList<int>({MessageModel::Info, MessageModel::Warning, MessageModel::Error}));
        QCOMPARE(texts(channel()).size(), inChannel);

        // The answer to a command given in the channel: there too
        session->sendInput(channel(), u"/quote SETNAME :A new name"_s);
        QTRY_VERIFY(server->sent("SETNAME :A new name"));
        server->send(":srv FAIL SETNAME INVALID_REALNAME :Realname is not valid");
        QTRY_COMPARE(lastText(channel()), u"Realname is not valid"_s);
        QCOMPARE(kinds(channel()).constLast(), int(MessageModel::Error));
        QCOMPARE(lastText(console), u"Realname is not valid"_s);

        // About a channel open here: told there, wherever it was asked
        server->send(":srv WARN RENAME SLOW_DOWN #adirc #adirc2 :Renaming takes a while here");
        QTRY_COMPARE(lastText(channel()), u"Renaming takes a while here"_s);
        QCOMPARE(kinds(channel()).constLast(), int(MessageModel::Warning));

        // A nick asked with /nick, reserved for another account (Ergo): told
        // as a refused nick, where it was asked
        session->sendInput(channel(), u"/nick bob"_s);
        QTRY_VERIFY(server->sent("NICK bob"));
        server->send(":srv FAIL NICK NICKNAME_RESERVED bob :Nickname is reserved by a different account");
        QTRY_VERIFY(lastText(channel()).contains(u"bob"_s));
        QVERIFY(lastText(channel()).contains(u"Nickname is reserved by a different account"_s));
        QCOMPARE(lastText(console), u"Nickname is reserved by a different account"_s);
        QCOMPARE(session->nick(), u"adrien"_s);

        // Without its description: its code; not one of them: as it came
        server->send(":srv FAIL SETNAME INVALID_REALNAME :");
        QTRY_COMPARE(lastText(console), u"INVALID_REALNAME"_s);
        server->send(":srv FAIL ODD");
        QTRY_COMPARE(lastText(console), u"FAIL ODD"_s);
    }

    // Messages deleted (draft/message-redaction): by their author, by an
    // operator, ours once the server sends it back, in private; those not
    // here ignored; the server's refusal told where it was asked
    void redaction()
    {
        join(true, "message-tags echo-message server-time standard-replies draft/message-redaction");
        QTRY_VERIFY(session->canRedact());
        Buffer *b = channel();
        const MessageModel *m = b->messages();
        QSignalSpy redacted(session, &IrcSession::messageRedacted);
        server->send("@msgid=a1 :alice!a@alice.example PRIVMSG #adirc :a typo");
        server->send("@msgid=b1 :bob!b@bob.example PRIVMSG #adirc :spam spam");
        server->send("@msgid=s1 :adrien!u@adrien.example PRIVMSG #adirc :mine");
        QTRY_VERIFY(m->message(u"s1"_s));
        const auto html = [m](const QString &msgid) {
            return m->data(m->index(m->rowOf(msgid)), MessageModel::HtmlRole).toString();
        };
        const auto gone = [](const Buffer *buffer, const QString &msgid) {
            const MessageModel *model = buffer->messages();
            return model->data(model->index(model->rowOf(msgid)), MessageModel::RedactedRole).toBool();
        };

        // By its author, with a reason; by an operator
        server->send(":alice!a@alice.example REDACT #adirc a1 :\x02oops\x02");
        QTRY_VERIFY(gone(b, u"a1"_s));
        QCOMPARE(html(u"a1"_s), u"Message deleted: oops"_s);
        server->send(":carol!c@carol.example REDACT #adirc b1 :spam");
        QTRY_VERIFY(gone(b, u"b1"_s));
        QCOMPARE(html(u"b1"_s), u"Message deleted by carol: spam"_s);
        QCOMPARE(redacted.count(), 2);
        QCOMPARE(redacted.at(0), (QVariantList{u"#adirc"_s, u"a1"_s}));

        // Ours: asked, deleted once the server sends it back, under the nick
        // of now
        QVERIFY(session->redact(b, u"s1"_s));
        QTRY_VERIFY(server->sent("REDACT #adirc s1"));
        server->send(":srv PING :sync1");
        QTRY_VERIFY(server->sent("PONG :sync1") || server->sent("PONG sync1"));
        QVERIFY(!gone(b, u"s1"_s));
        server->send(":adrien!u@adrien.example NICK adrien_");
        QTRY_COMPARE(session->nick(), u"adrien_"_s);
        server->send(":adrien_!u@adrien.example REDACT #adirc s1");
        QTRY_VERIFY(gone(b, u"s1"_s));
        QCOMPARE(html(u"s1"_s), u"Message deleted"_s);
        // Not again, nor one not here, nor where none can be
        QVERIFY(!session->redact(b, u"s1"_s));
        QVERIFY(!session->redact(b, u"zz"_s));
        QVERIFY(!session->redact(b, QString()));
        QVERIFY(!session->redact(session->serverBuffer(), u"s1"_s));
        QVERIFY(!session->redact(nullptr, u"s1"_s));

        // One not here, one that is not a message: nothing changes
        const int lines = m->count();
        server->send(":alice!a@alice.example REDACT #adirc zz :what?");
        server->send(":alice!a@alice.example REDACT #adirc");
        server->send(":alice!a@alice.example REDACT #nowhere a1");
        server->send(":srv PING :sync2");
        QTRY_VERIFY(server->sent("PONG :sync2") || server->sent("PONG sync2"));
        QCOMPARE(m->count(), lines);
        QVERIFY(!texts(b).contains(u"what?"_s));

        // Refused: told in the channel
        server->send("@msgid=a2 :alice!a@alice.example PRIVMSG #adirc :keep it");
        QTRY_VERIFY(m->message(u"a2"_s));
        QVERIFY(session->redact(b, u"a2"_s));
        QTRY_VERIFY(server->sent("REDACT #adirc a2"));
        server->send(":srv FAIL REDACT REDACT_FORBIDDEN #adirc a2 :You are not authorised to delete this message");
        QTRY_COMPARE(lastText(b), u"You are not authorised to delete this message"_s);
        QVERIFY(!gone(b, u"a2"_s));
        QCOMPARE(html(u"a2"_s), u"keep it"_s);

        // In private: alice's to us, in her conversation; ours to her
        server->send("@msgid=p1 :alice!a@alice.example PRIVMSG adrien_ :psst");
        QTRY_VERIFY(session->findBuffer(u"alice"_s));
        Buffer *q = session->findBuffer(u"alice"_s);
        QTRY_VERIFY(q->messages()->message(u"p1"_s));
        server->send(":alice!a@alice.example REDACT adrien_ p1");
        QTRY_VERIFY(gone(q, u"p1"_s));
        QCOMPARE(redacted.constLast(), (QVariantList{u"alice"_s, u"p1"_s}));
        server->send("@msgid=p2 :adrien_!u@adrien.example PRIVMSG alice :hm");
        QTRY_VERIFY(q->messages()->message(u"p2"_s));
        QVERIFY(session->redact(q, u"p2"_s));
        QTRY_VERIFY(server->sent("REDACT alice p2"));
        server->send(":adrien_!u@adrien.example REDACT alice p2");
        QTRY_VERIFY(gone(q, u"p2"_s));
        // Refused there: told there
        server->send("@msgid=p3 :alice!a@alice.example PRIVMSG adrien_ :mine, not yours");
        QTRY_VERIFY(q->messages()->message(u"p3"_s));
        QVERIFY(session->redact(q, u"p3"_s));
        QTRY_VERIFY(server->sent("REDACT alice p3"));
        server->send(":srv FAIL REDACT REDACT_FORBIDDEN alice p3 :You may only delete your own messages");
        QTRY_COMPARE(lastText(q), u"You may only delete your own messages"_s);
        QVERIFY(!gone(q, u"p3"_s));

        // Its conversation closed: told all the same (its logs)
        session->closeBuffer(q);
        QVERIFY(!session->findBuffer(u"alice"_s));
        server->send(":alice!a@alice.example REDACT adrien_ p3");
        QTRY_COMPARE(redacted.constLast(), (QVariantList{u"alice"_s, u"p3"_s}));
        QVERIFY(!session->findBuffer(u"alice"_s));
        QCOMPARE(session->buffers().size(), 1);

        // A channel left: no longer
        server->send(":adrien_!u@adrien.example PART #adirc");
        QTRY_VERIFY(!b->isActive());
        QVERIFY(!session->redact(b, u"a2"_s));
    }

    // In the server's history: the lines a REDACT of the batch deletes are
    // shown deleted, those already here deleted
    void redactionInHistory()
    {
        join(true, "message-tags server-time batch draft/chathistory draft/message-redaction");
        QTRY_VERIFY(!server->lineStarting("CHATHISTORY LATEST #adirc").isEmpty());
        Buffer *b = channel();
        server->send(":srv BATCH +h chathistory #adirc");
        server->send("@batch=h;msgid=o1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :oops");
        server->send("@batch=h;msgid=o2;time=2026-01-01T10:01:00.000Z :bob!b@bob.example PRIVMSG #adirc :still here");
        server->send("@batch=h;msgid=o3;time=2026-01-01T10:02:00.000Z :carol!c@carol.example REDACT #adirc o1 :typo");
        server->send("@batch=h;msgid=o4;time=2026-01-01T10:03:00.000Z :adrien!u@adrien.example PRIVMSG #adirc :mine");
        server->send("@batch=h;msgid=o5;time=2026-01-01T10:04:00.000Z :adrien!u@adrien.example REDACT #adirc o4");
        server->send(":srv BATCH -h");
        QTRY_VERIFY(texts(b).contains(u"still here"_s));
        const MessageModel *m = b->messages();
        const auto role = [m](const QString &msgid, int role) { return m->data(m->index(m->rowOf(msgid)), role); };
        QVERIFY(role(u"o1"_s, MessageModel::RedactedRole).toBool());
        QCOMPARE(role(u"o1"_s, MessageModel::HtmlRole).toString(), u"Message deleted by carol: typo"_s);
        QVERIFY(role(u"o4"_s, MessageModel::RedactedRole).toBool());
        QCOMPARE(role(u"o4"_s, MessageModel::HtmlRole).toString(), u"Message deleted"_s);
        QVERIFY(!role(u"o2"_s, MessageModel::RedactedRole).toBool());
        QVERIFY(!texts(b).contains(u"oops"_s));
        QVERIFY(!texts(b).contains(u"mine"_s));
        QCOMPARE(m->rowOf(u"o3"_s), -1);
        QCOMPARE(m->rowOf(u"o5"_s), -1);

        // A later page deleting a line already here
        server->send(":srv BATCH +p chathistory #adirc");
        server->send("@batch=p;msgid=o6;time=2026-01-01T10:05:00.000Z :bob!b@bob.example REDACT #adirc o2");
        server->send(":srv BATCH -p");
        QTRY_VERIFY(role(u"o2"_s, MessageModel::RedactedRole).toBool());
        QCOMPARE(role(u"o2"_s, MessageModel::HtmlRole).toString(), u"Message deleted"_s);
    }

    // Lines of text as messages of several lines (draft/multiline): a long
    // line in parts joined again (concat), blank lines kept between others,
    // as many messages as the server's limits need
    // A network in Windows-1252: what is written goes in it, with ? for
    // what it does not have, shown as it went and said once; a line in it
    // is read in it, one in UTF-8 as UTF-8
    // A certificate that cannot be verified, where the server requires a
    // secure connection (STS): said, never offered to be trusted
    void stsCertificateNotTrusted()
    {
        FakeServer tls(u":/tls/server-a.pem"_s);
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.autoReconnect = false;
        config.logKey = u"test"_s;
        session = new IrcSession(config, nullptr, this);
        session->connection()->setStsPolicy(tls.port(), QDateTime::currentDateTimeUtc().addDays(1));
        session->connection()->open();
        QTRY_VERIFY(texts(session->serverBuffer()).join(u' ').contains(u"requires a secure connection (STS)"_s));
        QVERIFY(session->rejectedCertificate().isEmpty());
        QVERIFY(server->lines.isEmpty());
    }

    // An account created (IRCv3 draft/account-registration), verified
    void accountRegistration()
    {
        join(true, "draft/account-registration=email-required,min-password-length=10");
        const QVariantMap offer = session->accountRegistration();
        QVERIFY(offer.value(u"cap"_s).toBool());
        QVERIFY(offer.value(u"emailRequired"_s).toBool());
        QVERIFY(!offer.value(u"customAccountName"_s).toBool());
        QCOMPARE(offer.value(u"minPassword"_s).toInt(), 10);
        QSignalSpy answered(session, &IrcSession::registrationAnswered);

        session->registerAccount(QString(), u"maya@example.org"_s, u"correct horse"_s);
        QTRY_VERIFY(server->sent("REGISTER * maya@example.org :correct horse"));
        server->send("FAIL REGISTER WEAK_PASSWORD adrien :Too easy to guess");
        QTRY_COMPARE(answered.size(), 1);
        QCOMPARE(answered.at(0).at(0).toString(), u"failed"_s);
        QCOMPARE(answered.at(0).at(2).toString(), u"WEAK_PASSWORD"_s);
        session->registerAccount(QString(), u"maya@example.org"_s, u"correct horse battery"_s);
        server->send(":srv REGISTER VERIFICATION_REQUIRED adrien :A code was sent to maya@example.org");
        QTRY_COMPARE(answered.size(), 2);
        QCOMPARE(answered.at(1).at(0).toString(), u"verify"_s);
        QCOMPARE(answered.at(1).at(1).toString(), u"adrien"_s);
        session->verifyAccount(u"adrien"_s, u" 39gvcdg4 "_s);
        QTRY_VERIFY(server->sent("VERIFY adrien 39gvcdg4"));
        server->send(":srv VERIFY SUCCESS adrien :Account successfully registered");
        QTRY_COMPARE(answered.size(), 3);
        QCOMPARE(answered.at(2).at(0).toString(), u"success"_s);
        // The password never shown
        const QString console = texts(session->serverBuffer()).join(u' ');
        QVERIFY(!console.contains(u"horse"_s));
        QVERIFY(console.contains(u"Account adrien created"_s));
    }

    // Without the capability: NickServ, its answers given back
    void accountByNickServ()
    {
        join();
        QVERIFY(!session->accountRegistration().value(u"cap"_s).toBool());
        QSignalSpy answered(session, &IrcSession::registrationAnswered);
        session->registerAccount(QString(), u"maya@example.org"_s, u"correct-horse"_s);
        QTRY_VERIFY(server->sent("PRIVMSG NickServ :REGISTER correct-horse maya@example.org"));
        server->send(":NickServ!NickServ@services. NOTICE adrien :\x02" "adrien\x02 is now registered to \x02maya@example.org\x02.");
        QTRY_COMPARE(answered.size(), 1);
        QCOMPARE(answered.at(0).at(0).toString(), u"service"_s);
        QCOMPARE(answered.at(0).at(3).toString(), u"adrien is now registered to maya@example.org."_s);
        // Someone else's notice: not an answer
        server->send(":alice!a@alice.example NOTICE adrien :hello");
        sync("a1");
        QCOMPARE(answered.size(), 1);
        for (const Buffer *b : session->buffers())
            QVERIFY(!texts(b).join(u' ').contains(u"horse"_s));
    }

    // IRCv3 bot mode: the BOT flag of WHO, the bot tag of a message
    void bots()
    {
        join();
        QTRY_VERIFY(server->sent("WHO #adirc"));
        server->send(":srv 005 adrien BOT=B :are supported by this server");
        server->send(":srv 352 adrien #adirc b bob.example srv bob HB :0 Bob the bot");
        server->send(":srv 352 adrien #adirc a alice.example srv alice H@ :0 Alice");
        server->send(":srv 315 adrien #adirc :End of /WHO list.");
        Buffer *b = channel();
        UserListModel *users = b->users();
        const auto bot = [users](const QString &nick) {
            for (int i = 0; i < users->rowCount(); ++i) {
                if (users->data(users->index(i), UserListModel::NickRole).toString() == nick)
                    return users->data(users->index(i), UserListModel::BotRole).toBool();
            }
            return false;
        };
        QTRY_VERIFY(bot(u"bob"_s));
        QVERIFY(!bot(u"alice"_s));

        MessageModel *m = b->messages();
        const auto lastBot = [m] { return m->data(m->index(m->rowCount() - 1), MessageModel::BotRole).toBool(); };
        server->send(":bob!b@bob.example PRIVMSG #adirc :.help for my commands");
        QTRY_COMPARE(lastText(b), u".help for my commands"_s);
        QVERIFY(lastBot());
        QVERIFY(m->data(m->index(m->rowCount() - 1), MessageModel::SpokenRole).toString().startsWith(u"bob (bot): "_s));
        server->send(":alice!a@alice.example PRIVMSG #adirc :hi");
        QTRY_COMPARE(lastText(b), u"hi"_s);
        QVERIFY(!lastBot());
        // The tag (its value ignored) makes a bot of whoever sends it
        server->send("@bot=future :alice!a@alice.example PRIVMSG #adirc :beep");
        QTRY_COMPARE(lastText(b), u"beep"_s);
        QVERIFY(lastBot());
        QTRY_VERIFY(bot(u"alice"_s));
    }

    // Personal commands: made with /alias, run with their words; adIRC's
    // own commands keep their names; one that calls itself stops
    void personalCommands()
    {
        join();
        Aliases aliases;
        session->setAliases(&aliases);
        Buffer *b = channel();
        session->sendInput(b, u"/alias hi say Hello $1, from $chan!"_s);
        QCOMPARE(aliases.expansionOf(u"hi"_s), u"say Hello $1, from $chan!"_s);
        session->sendInput(b, u"/hi bob"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :Hello bob, from #adirc!"));
        session->sendInput(b, u"/hi"_s);
        QVERIFY(lastText(b).startsWith(u"/hi needs at least 1 words"_s));
        session->sendInput(b, u"/alias join part"_s);
        QVERIFY(lastText(b).startsWith(u"/join is a command of adIRC"_s));
        QVERIFY(!aliases.expansionOf(u"join"_s));
        session->sendInput(b, u"/alias loop loop"_s);
        session->sendInput(b, u"/loop"_s);
        QVERIFY(lastText(b).contains(u"too deep"_s));
        // /say: the text as it is, a / at its start too
        session->sendInput(b, u"/say /not a command"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :/not a command"));
        session->sendInput(b, u"/unalias HI"_s);
        QVERIFY(!aliases.expansionOf(u"hi"_s));
        session->setAliases(nullptr);
    }

    // A conversation shown in a window of its own: no unread messages
    // there; as before once it is closed
    void shownApart()
    {
        join();
        Buffer *b = channel();
        b->setShownApart(true);
        QVERIFY(b->isShown());
        server->send(":alice!a@alice.example PRIVMSG #adirc :seen at once");
        QTRY_COMPARE(lastText(b), u"seen at once"_s);
        QCOMPARE(b->unreadCount(), 0);
        b->setShownApart(false);
        server->send(":alice!a@alice.example PRIVMSG #adirc :waiting");
        QTRY_COMPARE(lastText(b), u"waiting"_s);
        QCOMPARE(b->unreadCount(), 1);
        // Shown again: read
        b->setShownApart(true);
        QCOMPARE(b->unreadCount(), 0);
    }

    // The channel or the nick of an irc:// link
    void linkTarget()
    {
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.autoReconnect = false;
        config.logKey = u"test"_s;
        session = new IrcSession(config, nullptr, this);
        QSignalSpy activated(session, &IrcSession::bufferActivated);

        // Not connected: the console shown, the channel joined once registered
        session->openLinkTarget(u"linux"_s, false, u"s3cret"_s);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.last().at(0).value<Buffer *>(), session->serverBuffer());
        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien"));
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 005 adrien CHANTYPES=&# :are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        // Joined at the welcome (001), before the server's channel types
        // (005): # then, as the channels joined on connect
        QTRY_VERIFY(server->sent("JOIN #linux s3cret"));
        server->send(":adrien!u@adrien.example JOIN #linux");
        QTRY_COMPARE(activated.last().at(0).value<Buffer *>(), session->findBuffer(u"#linux"_s));
        // Connected: the server's first channel type when the link has none
        session->openLinkTarget(u"local"_s, false);
        QTRY_VERIFY(server->sent("JOIN &local"));
        server->send(":adrien!u@adrien.example JOIN &local");
        QTRY_COMPARE(activated.last().at(0).value<Buffer *>(), session->findBuffer(u"&local"_s));

        // A channel already joined: shown, not joined again
        const qsizetype joined = joins();
        session->openLinkTarget(u"#linux"_s, false);
        QCOMPARE(activated.last().at(0).value<Buffer *>(), session->findBuffer(u"#linux"_s));
        // A channel with its prefix, at once
        session->openLinkTarget(u"#adirc"_s, false);
        QTRY_VERIFY(server->sent("JOIN #adirc"));
        sync("l1");
        QCOMPARE(joins(), joined + 1);
        // A nick: the conversation
        session->openLinkTarget(u"bob"_s, true);
        Buffer *query = session->findBuffer(u"bob"_s);
        QVERIFY(query && query->type() == Buffer::Query);
        QCOMPARE(activated.last().at(0).value<Buffer *>(), query);
        // The server alone: its console
        session->openLinkTarget(QString(), false);
        QCOMPARE(activated.last().at(0).value<Buffer *>(), session->serverBuffer());
    }

    void networkEncoding()
    {
        join();
        Buffer *b = channel();
        ServerConfig config = session->config();
        config.connection.encoding = TextEncoding(TextEncoding::Windows1252);
        QVERIFY(!session->applyConfig(config)); // at once, without reconnecting
        QCOMPARE(session->encoding().id(), TextEncoding::Windows1252);

        session->sendInput(b, u"œuvre à 5 € 👍"_s);
        QTRY_VERIFY(server->raw.contains(QByteArray("PRIVMSG #adirc :\x9cuvre \xe0 5 \x80 ?")));
        QTRY_VERIFY(lastText(b).startsWith(u"Windows-1252, the encoding of this network, does not have"_s));
        QCOMPARE(texts(b).at(texts(b).size() - 2), u"œuvre à 5 € ?"_s);

        // A long message in several lines, an action: said once each
        qsizetype before = texts(b).size();
        const QString text = QStringList(120, u"mot 👍"_s).join(u' ');
        const int parts = session->outgoing(b, text).messages;
        QVERIFY(parts > 1);
        session->sendInput(b, text);
        QTRY_COMPARE_WITH_TIMEOUT(server->lines.filter(u"mot ? mot ?"_s).size(), parts, kSendMs);
        sync("t1");
        QCOMPARE(texts(b).size(), before + parts + 1);
        QVERIFY(lastText(b).startsWith(u"Windows-1252, the encoding"_s));
        before = texts(b).size();
        session->sendInput(b, u"/me salue 👋"_s);
        QTRY_VERIFY(server->raw.contains(QByteArray("PRIVMSG #adirc :\x01" "ACTION salue ?\x01")));
        sync("t2");
        QCOMPARE(texts(b).size(), before + 2);

        // Nothing to say when it can all be written; the tags in UTF-8
        before = texts(b).size();
        session->sendInput(b, u"déjà vu"_s);
        QTRY_VERIFY(server->raw.contains(QByteArray("PRIVMSG #adirc :d\xe9j\xe0 vu")));
        sync("t3");
        QCOMPARE(texts(b).size(), before + 1);
        QCOMPARE(lastText(b), u"déjà vu"_s);

        // Read in Windows-1252, or in UTF-8 when it is
        server->send(":alice!a@alice.example PRIVMSG #adirc :\x93\xe9t\xe9\x94 \x80");
        QTRY_COMPARE(lastText(b), u"“été” €"_s);
        server->send(":alice!a@alice.example PRIVMSG #adirc :d\xc3\xa9j\xc3\xa0 \xe2\x82\xac");
        QTRY_COMPARE(lastText(b), u"déjà €"_s);

        // Back to UTF-8
        config.connection.encoding = TextEncoding();
        QVERIFY(!session->applyConfig(config));
        before = texts(b).size();
        session->sendInput(b, u"œ 👍"_s);
        QTRY_VERIFY(server->raw.contains(QByteArray("PRIVMSG #adirc :\xc5\x93 \xf0\x9f\x91\x8d")));
        sync("t4");
        QCOMPARE(texts(b).size(), before + 1);
    }

    void multilineMessages()
    {
        using Part = IrcSession::MultilinePart;
        using Message = QList<Part>;
        const QList<Message> blanks = {{{u"one"_s}, {QString()}, {QString()}, {u"two"_s}}};
        QCOMPARE(IrcSession::multilineMessages({u"one"_s, QString(), u"  "_s, u"two"_s}, 100, 4096, 0), blanks);
        // None at either end
        const QList<Message> trimmed = {{{u"one"_s}, {u"two"_s}}};
        QCOMPARE(IrcSession::multilineMessages({QString(), u"one"_s, u"two"_s, u" "_s}, 100, 4096, 0), trimmed);
        QVERIFY(IrcSession::multilineMessages({QString(), u" "_s}, 100, 4096, 0).isEmpty());

        // A long line: in parts, each at most a line, ending with its space
        const QString words = QStringList(30, u"word"_s).join(u' '); // 149 bytes
        const QList<Message> long1 = IrcSession::multilineMessages({words, u"after"_s}, 100, 4096, 0);
        QCOMPARE(long1.size(), 1);
        const Message parts = long1.first();
        QCOMPARE(parts.size(), 3);
        QCOMPARE(parts.at(0).text, QStringList(20, u"word"_s).join(u' ') + u' ');
        QVERIFY(!parts.at(0).concat);
        QVERIFY(parts.at(1).concat);
        QCOMPARE(parts.at(0).text + parts.at(1).text, words);
        QCOMPARE(parts.at(2), (Part{u"after"_s, false}));

        // Within max-lines
        const QStringList five = {u"1"_s, u"2"_s, u"3"_s, u"4"_s, u"5"_s};
        const QList<Message> byLines = {{{u"1"_s}, {u"2"_s}}, {{u"3"_s}, {u"4"_s}}, {{u"5"_s}}};
        QCOMPARE(IrcSession::multilineMessages(five, 100, 4096, 2), byLines);
        // and max-bytes, a byte for each line break: "1\n2\n3" is 5
        const QList<Message> byBytes = {{{u"1"_s}, {u"2"_s}, {u"3"_s}}, {{u"4"_s}, {u"5"_s}}};
        QCOMPARE(IrcSession::multilineMessages(five, 100, 5, 0), byBytes);
        // The part that does not fit starts the next one, on a line of its
        // own; a blank line does not start one
        const QList<Message> split = IrcSession::multilineMessages({words, QString(), u"end"_s}, 100, 120, 0);
        QCOMPARE(split.size(), 2);
        QCOMPARE(split.at(0), (Message{{parts.at(0).text, false}}));
        QCOMPARE(split.at(1), (Message{{parts.at(1).text, false}, {QString()}, {u"end"_s}}));
        const QList<Message> blankAtCut = {{{u"1"_s}}, {{u"2"_s}}};
        QCOMPARE(IrcSession::multilineMessages({u"1"_s, QString(), u"2"_s}, 100, 1, 0), blankAtCut);
    }

    // Several lines written at once go as one message where the server
    // takes them, each command run in its place; as many as its limits need
    void multilineSent()
    {
        join(true, "batch draft/multiline=max-bytes=4096,max-lines=3 server-time");
        QTRY_VERIFY(session->connection()->hasCap(u"draft/multiline"_s));
        Buffer *b = channel();
        QCOMPARE(session->outgoing(b, u"hello\n\nworld"_s).lines, 2);
        QCOMPARE(session->outgoing(b, u"hello\n\nworld"_s).messages, 1);
        session->sendInput(b, u"hello\n\nworld"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("BATCH -multiline1"), kSendMs);
        QCOMPARE(sentBetween(u"BATCH +multiline1 draft/multiline #adirc"_s, u"BATCH -multiline1"_s),
                 (QStringList{u"BATCH +multiline1 draft/multiline #adirc"_s, u"@batch=multiline1 PRIVMSG #adirc hello"_s,
                              u"@batch=multiline1 PRIVMSG #adirc :"_s, u"@batch=multiline1 PRIVMSG #adirc world"_s,
                              u"BATCH -multiline1"_s}));
        // Without echo-message, shown at once: one line
        QCOMPARE(lastText(b), u"hello\n\nworld"_s);

        // The lines of text around a command: a message each side of it
        session->sendInput(b, u"one\ntwo\n/me waves\nthree\n//four"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("BATCH -multiline3"), kSendMs);
        const qsizetype action = server->lines.indexOf(u"PRIVMSG #adirc :\x01" "ACTION waves\x01"_s);
        QVERIFY(action > server->lines.indexOf(u"BATCH -multiline2"_s));
        QVERIFY(action < server->lines.indexOf(u"BATCH +multiline3 draft/multiline #adirc"_s));
        QCOMPARE(sentBetween(u"BATCH +multiline3 draft/multiline #adirc"_s, u"BATCH -multiline3"_s),
                 (QStringList{u"BATCH +multiline3 draft/multiline #adirc"_s, u"@batch=multiline3 PRIVMSG #adirc three"_s,
                              u"@batch=multiline3 PRIVMSG #adirc /four"_s, u"BATCH -multiline3"_s}));
        QCOMPARE(lastText(b), u"three\n/four"_s);

        // A line alone, as usual
        session->sendInput(b, u"alone\n\n"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("PRIVMSG #adirc alone"), kSendMs);
        QVERIFY(!server->sent("BATCH +multiline4 draft/multiline #adirc"));

        // More lines than max-lines: another message (here a line alone)
        QCOMPARE(session->outgoing(b, u"a\nb\nc\nd"_s).messages, 2);
        session->sendInput(b, u"a\nb\nc\nd"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("PRIVMSG #adirc d"), kSendMs);
        QCOMPARE(sentBetween(u"BATCH +multiline4 draft/multiline #adirc"_s, u"BATCH -multiline4"_s).size(), 5);

        // A long line: one message, its parts joined again
        const QString words = QStringList(100, u"word"_s).join(u' ');
        QCOMPARE(session->outgoing(b, words).lines, 1);
        QCOMPARE(session->outgoing(b, words).messages, 1);
        session->sendInput(b, words);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("BATCH -multiline5"), kSendMs);
        const QStringList parts = sentBetween(u"BATCH +multiline5 draft/multiline #adirc"_s, u"BATCH -multiline5"_s);
        QCOMPARE(parts.size(), 4);
        QVERIFY(parts.at(1).startsWith(u"@batch=multiline5 PRIVMSG #adirc :word word"_s));
        QVERIFY(parts.at(1).endsWith(u"word "_s));
        QVERIFY(parts.at(2).startsWith(u"@batch=multiline5;draft/multiline-concat PRIVMSG #adirc :word word"_s));
        QCOMPARE(lastText(b), words);

        // Nothing for the commands, nor where nothing is sent
        QCOMPARE(session->outgoing(b, u"/join #a\n/join #b"_s).lines, 0);
        QCOMPARE(session->outgoing(session->serverBuffer(), u"a\nb\nc\nd"_s).lines, 0);
        QCOMPARE(session->outgoing(nullptr, u"a\nb"_s).lines, 0);
    }

    // Without draft/multiline: a message each, without the blank lines
    void multilineNotOffered()
    {
        join(true, "batch server-time");
        Buffer *b = channel();
        const QString words = QStringList(100, u"word"_s).join(u' ');
        const QString text = u"a\nb\n\n  \nc\n"_s + words;
        QCOMPARE(session->outgoing(b, text).lines, 4);
        QCOMPARE(session->outgoing(b, text).messages, 5);
        session->sendInput(b, text);
        QTRY_COMPARE_WITH_TIMEOUT(server->lines.filter(u"PRIVMSG #adirc"_s).size(), 5, kSendMs);
        QCOMPARE(server->lines.filter(u"BATCH"_s).size(), 0);
        QCOMPARE(server->lines.filter(u"PRIVMSG #adirc :"_s).filter(QRegularExpression(u":\\s*$"_s)).size(), 0);
        QCOMPARE(texts(b).mid(texts(b).size() - 5, 3), (QStringList{u"a"_s, u"b"_s, u"c"_s}));

        // Too small a max-bytes, or max-lines 1: as if not offered
        cleanup();
        init();
        join(true, "batch draft/multiline=max-bytes=200 server-time");
        session->sendInput(channel(), u"a\nb"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc b"));
        QCOMPARE(server->lines.filter(u"BATCH"_s).size(), 0);
        cleanup();
        init();
        join(true, "batch draft/multiline=max-bytes=4096,max-lines=1 server-time");
        session->sendInput(channel(), u"a\nb"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc b"));
        QCOMPARE(server->lines.filter(u"BATCH"_s).size(), 0);
    }

    // The answer to a message: on the batch, its lines carry no tags
    void multilineReply()
    {
        join(true, "batch draft/multiline=max-bytes=4096 message-tags server-time");
        QTRY_VERIFY(session->canReply());
        Buffer *b = channel();
        server->send("@msgid=a1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :how?");
        QTRY_VERIFY(b->messages()->message(u"a1"_s));
        b->replyTo(u"a1"_s);
        session->sendInput(b, u"like\nthis"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("BATCH -multiline1"), kSendMs);
        QCOMPARE(sentBetween(u"@+draft/reply=a1;+reply=a1 BATCH +multiline1 draft/multiline #adirc"_s,
                             u"BATCH -multiline1"_s)
                     .size(),
                 4);
        QCOMPARE(server->lines.filter(u"reply"_s).size(), 1);
        QVERIFY(b->replyMsgid().isEmpty());
        const MessageModel *m = b->messages();
        QCOMPARE(m->data(m->index(m->rowCount() - 1), MessageModel::ReplySenderRole).toString(), u"alice"_s);
    }

    // A message of several lines received: one line, once all its lines
    // came, with the batch's tags; ours as the server sends it back
    void multilineReceived()
    {
        join(true, "batch draft/multiline=max-bytes=4096 message-tags echo-message server-time");
        Buffer *b = channel();
        server->send("@msgid=m1;time=2026-01-01T10:00:00.000Z :alice!a@alice.example BATCH +x draft/multiline #adirc");
        server->send("@batch=x :alice!a@alice.example PRIVMSG #adirc :first part");
        server->send("@batch=x;draft/multiline-concat :alice!a@alice.example PRIVMSG #adirc : and its end");
        server->send("@batch=x :alice!a@alice.example PRIVMSG #adirc :");
        server->send("@batch=x :alice!a@alice.example PRIVMSG #adirc :adrien: \x02second\x02");
        sync("x");
        QVERIFY(!b->messages()->message(u"m1"_s)); // not before its end
        server->send(":srv BATCH -x");
        QTRY_VERIFY(b->messages()->message(u"m1"_s));
        const MessageLine *l = b->messages()->message(u"m1"_s);
        QCOMPARE(l->text, u"first part and its end\n\nadrien: \x02second\x02"_s);
        QCOMPARE(l->sender, u"alice"_s);
        QVERIFY(l->highlight);
        QCOMPARE(l->time, QDateTime(QDate(2026, 1, 1), QTime(10, 0), QTimeZone::UTC));
        const MessageModel *m = b->messages();
        QVERIFY(m->data(m->index(m->rowOf(u"m1"_s)), MessageModel::HtmlRole).toString().contains(u"<br><br>"_s));

        // Ours, sent back: shown once
        session->sendInput(b, u"one\ntwo"_s);
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("BATCH -multiline1"), kSendMs);
        QVERIFY(!texts(b).contains(u"one\ntwo"_s));
        server->send("@msgid=m2 :adrien!u@adrien.example BATCH +y draft/multiline #adirc");
        server->send("@batch=y :adrien!u@adrien.example PRIVMSG #adirc one");
        server->send("@batch=y :adrien!u@adrien.example PRIVMSG #adirc two");
        server->send("BATCH -y");
        QTRY_VERIFY(b->messages()->message(u"m2"_s));
        QCOMPARE(texts(b).count(u"one\ntwo"_s), 1);
        QVERIFY(b->messages()->message(u"m2"_s)->self);

        // A CTCP among them, or other commands: each line as if alone
        server->send("@msgid=z1 :bob!b@bob.example BATCH +z draft/multiline #adirc");
        server->send("@batch=z :bob!b@bob.example PRIVMSG #adirc :\x01" "ACTION waves\x01");
        server->send("@batch=z :bob!b@bob.example PRIVMSG #adirc :hello");
        server->send("BATCH -z");
        QTRY_VERIFY(texts(b).contains(u"hello"_s));
        // The id of the message: the first line's
        QCOMPARE(b->messages()->message(u"z1"_s)->text, u"waves"_s);
        QCOMPARE(m->data(m->index(int(texts(b).indexOf(u"hello"_s))), MessageModel::MsgidRole).toString(), QString());

        // To us: the conversation with them; blank lines at either end left out
        server->send(":carol!c@carol.example BATCH +p draft/multiline adrien");
        server->send("@batch=p :carol!c@carol.example PRIVMSG adrien :");
        server->send("@batch=p :carol!c@carol.example PRIVMSG adrien :hi");
        server->send("@batch=p :carol!c@carol.example PRIVMSG adrien :there");
        server->send("@batch=p :carol!c@carol.example PRIVMSG adrien :");
        server->send("BATCH -p");
        QTRY_VERIFY(session->findBuffer(u"carol"_s));
        // After the line of the day
        QCOMPARE(texts(session->findBuffer(u"carol"_s)), (QStringList{QString(), u"hi\nthere"_s}));

        // One that does not end: forgotten with the connection
        server->send(":dave!d@dave.example BATCH +q draft/multiline #adirc");
        server->send("@batch=q :dave!d@dave.example PRIVMSG #adirc :lost");
        sync("q");
        session->connection()->close();
        QTRY_COMPARE(session->state(), int(IrcConnection::Disconnected));
        QVERIFY(!texts(b).contains(u"lost"_s));
    }

    // In the server's history, among the other messages
    void multilineInHistory()
    {
        join(true, "batch draft/multiline=max-bytes=4096 server-time message-tags draft/chathistory");
        QTRY_VERIFY(!server->lineStarting("CHATHISTORY LATEST #adirc").isEmpty());
        Buffer *b = channel();
        server->send(":srv BATCH +h chathistory #adirc");
        server->send("@batch=h;time=2026-01-01T10:00:00.000Z :alice!a@alice.example PRIVMSG #adirc :before");
        server->send("@batch=h;msgid=m1;time=2026-01-01T10:01:00.000Z :bob!b@bob.example BATCH +m draft/multiline #adirc");
        server->send("@batch=m :bob!b@bob.example PRIVMSG #adirc :line one");
        server->send("@batch=m :bob!b@bob.example PRIVMSG #adirc :line two");
        server->send("@batch=h :srv BATCH -m");
        server->send("@batch=h;time=2026-01-01T10:02:00.000Z :alice!a@alice.example PRIVMSG #adirc :after");
        sync("h");
        QVERIFY(!texts(b).contains(u"before"_s)); // the history comes at once
        server->send(":srv BATCH -h");
        QTRY_VERIFY(texts(b).contains(u"after"_s));
        const QStringList lines = texts(b);
        const qsizetype at = lines.indexOf(u"line one\nline two"_s);
        QVERIFY(at > 0);
        QCOMPARE(lines.at(at - 1), u"before"_s);
        QCOMPARE(lines.at(at + 1), u"after"_s);
        QCOMPARE(b->messages()->message(u"m1"_s)->time, QDateTime(QDate(2026, 1, 1), QTime(10, 1), QTimeZone::UTC));
    }

    // Another nick taken, then the configured one asked again while not
    // connected: the one the next connection asks for
    void nickBackWhileDisconnected()
    {
        join();
        session->sendInput(channel(), u"/nick other"_s);
        QTRY_VERIFY(server->sent("NICK other"));
        server->send(":adrien!u@adrien.example NICK other");
        QTRY_COMPARE(session->nick(), u"other"_s);
        session->connection()->close();
        QTRY_COMPARE(session->state(), int(IrcConnection::Disconnected));
        QCOMPARE(session->nick(), u"other"_s);

        session->sendInput(session->serverBuffer(), u"/nick adrien"_s);
        QCOMPARE(session->nick(), u"adrien"_s);
        server->lines.clear();
        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien"));
        QVERIFY(!server->sent("NICK other"));
    }

    // soju's networks: listed after the welcome, then told as they change;
    // added, changed and removed from here
    void bouncerNetworks()
    {
        soju("batch soju.im/bouncer-networks soju.im/bouncer-networks-notify");
        QVERIFY(!session->isBouncer());
        QSignalSpy changed(session, &IrcSession::bouncerChanged);
        server->send(":srv BATCH +n soju.im/bouncer-networks");
        server->send("@batch=n :srv BOUNCER NETWORK 10 host=irc.libera.chat;port=6697;tls=1;state=disconnected;"
                     "error=Connection\\srefused");
        server->send("@batch=n :srv BOUNCER NETWORK 2 name=OFTC;host=irc.oftc.net;state=connected");
        QVERIFY(changed.isEmpty());
        server->send(":srv BATCH -n");
        QTRY_VERIFY(session->isBouncer());
        QCOMPARE(changed.size(), 1);
        // In the order of their ids; by the name, else the host
        QCOMPARE(bouncerList(), (QStringList{u"2 OFTC"_s, u"10 irc.libera.chat"_s}));
        QCOMPARE(session->bouncerNetworkList().at(1).toMap().value(u"error"_s).toString(), u"Connection refused"_s);
        // soju tells it all: nothing asked
        QVERIFY(!server->sent("BOUNCER LISTNETWORKS"));

        // What changes
        server->send(":srv BOUNCER NETWORK 10 name=Libera;state=connected;error");
        QTRY_COMPARE(changed.size(), 2);
        QCOMPARE(bouncerList(), (QStringList{u"2 OFTC"_s, u"10 Libera"_s}));
        QVERIFY(!session->bouncerNetworkList().at(1).toMap().contains(u"error"_s));
        QCOMPARE(session->bouncerNetworkList().at(1).toMap().value(u"state"_s).toString(), u"connected"_s);
        server->send(":srv BOUNCER NETWORK 2 *");
        QTRY_COMPARE(changed.size(), 3);
        QCOMPARE(bouncerList(), QStringList{u"10 Libera"_s});

        // Asked for: the attributes escaped, a value emptied as the key alone
        QSignalSpy replied(session, &IrcSession::bouncerReplied);
        QSignalSpy failed(session, &IrcSession::bouncerFailed);
        session->addBouncerNetwork({{u"name"_s, u"My net"_s}, {u"host"_s, u"irc.example.org"_s}, {u"tls"_s, true}});
        QTRY_VERIFY(server->sent("BOUNCER ADDNETWORK host=irc.example.org;name=My\\snet;tls=1"));
        server->send(":srv BOUNCER ADDNETWORK 11");
        QTRY_COMPARE(replied.size(), 1);
        QCOMPARE(replied.at(0), (QVariantList{u"ADDNETWORK"_s, u"11"_s}));
        session->changeBouncerNetwork(u"10"_s, {{u"nickname"_s, u"maya"_s}, {u"realname"_s, QString()}});
        QTRY_VERIFY(server->sent("BOUNCER CHANGENETWORK 10 nickname=maya;realname"));
        // Nothing to change: nothing asked
        session->changeBouncerNetwork(u"10"_s, {});
        session->removeBouncerNetwork(u"10"_s);
        QTRY_VERIFY(server->sent("BOUNCER DELNETWORK 10"));
        QCOMPARE(server->lines.filter(QRegularExpression(u"^BOUNCER CHANGENETWORK"_s)).size(), 1);

        // Refused: why, and the attribute at fault when there is one
        server->send(":srv FAIL BOUNCER INVALID_ATTRIBUTE CHANGENETWORK 10 port :Invalid port");
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.at(0), (QVariantList{u"CHANGENETWORK"_s, u"INVALID_ATTRIBUTE"_s, u"port"_s, u"Invalid port"_s}));
        QVERIFY(lastText(session->serverBuffer()).contains(u"Invalid port"_s));
        server->send(":srv FAIL BOUNCER UNKNOWN_ERROR DELNETWORK 10 :Something broke");
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.at(1), (QVariantList{u"DELNETWORK"_s, u"UNKNOWN_ERROR"_s, QString(), u"Something broke"_s}));
        QVERIFY(session->isConnected());

        // Disconnected: listed again on the next connection
        session->connection()->close();
        QTRY_VERIFY(!session->isBouncer());
        QTRY_VERIFY(changed.size() >= 4);
    }

    // A bouncer that tells nothing by itself: asked for the list
    void bouncerNetworksAsked()
    {
        soju("batch soju.im/bouncer-networks");
        QTRY_VERIFY(server->sent("BOUNCER LISTNETWORKS"));
        server->send(":srv BATCH +l soju.im/bouncer-networks");
        server->send("@batch=l :srv BOUNCER NETWORK 1 name=Libera;host=irc.libera.chat");
        server->send(":srv BATCH -l");
        QTRY_VERIFY(session->isBouncer());
        QCOMPARE(bouncerList(), QStringList{u"1 Libera"_s});
    }

    // One of its networks, on its own: soju joins its channels, and tells
    // nothing of the others
    void bouncerNetworkBound()
    {
        soju("batch soju.im/bouncer-networks soju.im/bouncer-networks-notify", u"1"_s);
        QVERIFY(!server->lineStarting("CAP REQ ").contains(u"bouncer-networks-notify"_s));
        QCOMPARE(session->bouncerNetwork(), u"1"_s);
        server->send(":srv BOUNCER NETWORK 2 name=OFTC;host=irc.oftc.net");
        sync("bound");
        QVERIFY(session->bouncerNetworkList().isEmpty());
        QVERIFY(!session->isBouncer());
        QCOMPARE(joins(), 0);
        QVERIFY(!server->sent("BOUNCER LISTNETWORKS"));

        // What the bouncer says of the network
        QSignalSpy state(session, &IrcSession::bouncerStateChanged);
        session->setBouncerState(u"disconnected"_s, u"Connection refused"_s);
        QCOMPARE(state.size(), 1);
        session->setBouncerState(u"disconnected"_s, u"Connection refused"_s);
        QCOMPARE(state.size(), 1);
        QCOMPARE(session->bouncerError(), u"Connection refused"_s);
    }

    // The network is gone from the bouncer, or the bouncer wants an account:
    // not tried again, and said why
    void bouncerNetworkRefused_data()
    {
        QTest::addColumn<QByteArray>("fail");
        QTest::addColumn<QString>("shown");
        QTest::newRow("gone") << QByteArray(":srv FAIL BOUNCER INVALID_NETID 7 :Unknown network ID")
                              << u"no longer on the bouncer"_s;
        QTest::newRow("no account") << QByteArray(":srv FAIL BOUNCER ACCOUNT_REQUIRED BIND :Authentication required")
                                    << u"signed in with SASL"_s;
    }

    void bouncerNetworkRefused()
    {
        QFETCH(QByteArray, fail);
        QFETCH(QString, shown);
        soju("soju.im/bouncer-networks", u"7"_s, false);
        server->send(fail);
        QTRY_COMPARE(session->state(), int(IrcConnection::Disconnected));
        const QString console = texts(session->serverBuffer()).join(u'\n');
        QVERIFY2(console.contains(shown), qPrintable(console));
    }
};

QTEST_GUILESS_MAIN(TestIrcSession)
#include "tst_ircsession.moc"
