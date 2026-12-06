// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"
#include "fakeserver.h"
#include "ircsession.h"
#include "masklistmodel.h"

#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

// A session (IrcSession) against a scripted server: what it asks, and what
// the channels and their windows learn from the answers
class TestIrcSession : public QObject
{
    Q_OBJECT

    FakeServer *server = nullptr;
    IrcSession *session = nullptr;

    // Connected as adrien to the end of the welcome, then in #adirc: an
    // operator there, or not
    void join(bool op = true)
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
};

QTEST_GUILESS_MAIN(TestIrcSession)
#include "tst_ircsession.moc"
