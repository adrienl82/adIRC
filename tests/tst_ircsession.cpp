// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"
#include "fakeserver.h"
#include "ircsession.h"
#include "masklistmodel.h"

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
        server->send(":srv PING :sync");
        QTRY_VERIFY(server->sent("PONG :sync") || server->sent("PONG sync"));
        QCOMPARE(server->lines.filter(u"@"_s), QStringList());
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
};

QTEST_GUILESS_MAIN(TestIrcSession)
#include "tst_ircsession.moc"
