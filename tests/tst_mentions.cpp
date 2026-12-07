// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"
#include "fakeserver.h"
#include "ircsession.h"
#include "linklist.h"
#include "mentionlist.h"
#include "messagelog.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

// The messages meant for the user (MentionList) as a session against a
// scripted server gets them: which ones, in what order, read again from the
// logs, and shown in their conversation or among the lines around them. The
// links of a conversation (LinkList) the same way.
class TestMentions : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> dir;
    FakeServer *server = nullptr;
    MessageLog *log = nullptr;
    IrcSession *session = nullptr;
    MentionList *mentions = nullptr;

    // A list that names the network and finds the conversations of the
    // session, as ClientController's does
    template<typename List = MentionList>
    List *makeList(MessageLog *from)
    {
        auto *list = new List(from, this);
        list->setNetworkNamer([](const QString &key) { return key == u"test"_s ? u"Test network"_s : QString(); });
        list->setBufferFinder([this](const QString &network, const QString &name) -> Buffer * {
            if (!session || network != session->logKey())
                return nullptr;
            return name == IrcSession::serverLogName() ? session->serverBuffer() : session->findBuffer(name);
        });
        return list;
    }

    // The session connected as adrien, in #adirc with alice and bob, its
    // lines logged (or not) and told to the list
    void start(bool logged = true)
    {
        if (logged) {
            log = new MessageLog(dir->filePath(u"logs.sqlite"_s), this);
            QTRY_VERIFY(log->isReady());
        }
        ServerConfig config;
        config.connection.host = u"127.0.0.1"_s;
        config.connection.port = server->port();
        config.connection.tls = false;
        config.connection.nick = u"adrien"_s;
        config.connection.user = u"u"_s;
        config.connection.realName = u"Real Name"_s;
        config.connection.autoReconnect = false;
        config.logKey = u"test"_s;
        session = new IrcSession(config, log, this);
        mentions = makeList(log);
        connect(session, &IrcSession::messageAdded, this,
                [this](Buffer *b, const MessageLine &l) { mentions->add(session->logKey(), b, l); });
        session->connection()->open();
        QTRY_VERIFY(server->sent("NICK adrien"));
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 005 adrien PREFIX=(ov)@+ CHANTYPES=#& :are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_VERIFY(session->isConnected());
        server->send(":adrien!u@adrien.example JOIN #adirc");
        server->send(":srv 353 adrien = #adirc :@adrien alice +bob");
        server->send(":srv 366 adrien #adirc :End of /NAMES list.");
        QTRY_VERIFY(channel() && channel()->isActive());
    }

    Buffer *channel() const { return session ? session->findBuffer(u"#adirc"_s) : nullptr; }

    // What came before was handled: the server's PING answered after it
    void sync(const QByteArray &token)
    {
        server->send(":srv PING :" + token);
        QTRY_VERIFY(server->sent("PONG " + token));
    }

    // Lines for the user, and others: a mention in the channel, a private
    // message, a notice and an action in private; not the channel's other
    // lines, a notice out of a private conversation, nor the user's own
    void receive()
    {
        server->send(":alice!a@alice.example PRIVMSG #adirc :adrien: are you there?");
        server->send(":bob!b@bob.example PRIVMSG #adirc :just chatting");
        server->send(":alice!a@alice.example PRIVMSG adrien :hello in \x02private\x02");
        server->send(":carol!c@carol.example JOIN #adirc");
        server->send(":alice!a@alice.example NOTICE adrien :a private notice");
        server->send(":bob!b@bob.example NOTICE adrien :a notice without a conversation");
        server->send(":alice!a@alice.example PRIVMSG adrien :\x01" "ACTION waves\x01");
        sync("received");
        session->sendInput(session->findBuffer(u"alice"_s), u"my answer"_s);
        QTRY_VERIFY(server->sent("PRIVMSG alice :my answer"));
    }

    // "conversation|sender|text" as the list shows them, newest first
    static QStringList rows(const MentionList *list)
    {
        QStringList out;
        const SearchResultModel *model = list->results();
        for (int r = 0; r < model->count(); ++r) {
            const QModelIndex i = model->index(r);
            out << i.data(SearchResultModel::BufferRole).toString() + u'|'
                       + i.data(SearchResultModel::SenderRole).toString() + u'|' + model->rowAt(r)->marked;
        }
        return out;
    }

    static QStringList texts(const MessageModel *model)
    {
        QStringList out;
        for (int r = 0; r < model->rowCount(); ++r)
            out << model->data(model->index(r), MessageModel::TextRole).toString();
        return out;
    }

    // "sender|link" as the links panel shows them, newest first
    static QStringList linkRows(const LinkList *list)
    {
        QStringList out;
        const SearchResultModel *model = list->results();
        for (int r = 0; r < model->count(); ++r) {
            const QModelIndex i = model->index(r);
            out << i.data(SearchResultModel::SenderRole).toString() + u'|'
                       + i.data(SearchResultModel::LinkRole).toString();
        }
        return out;
    }

    static QString contextLine(const LogLineList *list)
    {
        const MessageModel *context = list->context();
        return context->data(context->index(list->contextRow()), MessageModel::TextRole).toString();
    }

    const QStringList received = {u"alice|alice|waves"_s, u"alice|alice|a private notice"_s,
                                  u"alice|alice|hello in private"_s, u"#adirc|alice|adrien: are you there?"_s};

private slots:
    void init()
    {
        dir = std::make_unique<QTemporaryDir>();
        QVERIFY(dir->isValid());
        server = new FakeServer;
        QVERIFY(server->port() > 0);
    }

    void cleanup()
    {
        delete mentions;
        mentions = nullptr;
        delete session;
        session = nullptr;
        delete log;
        log = nullptr;
        delete server;
        server = nullptr;
        dir.reset();
    }

    void listed()
    {
        start();
        receive();
        QCOMPARE(rows(mentions), received);
        const QModelIndex newest = mentions->results()->index(0);
        QCOMPARE(newest.data(SearchResultModel::NetworkRole).toString(), u"Test network"_s);
        QCOMPARE(newest.data(SearchResultModel::KindRole).toInt(), int(MessageModel::Action));
        QVERIFY(!newest.data(SearchResultModel::SelfRole).toBool());
        QVERIFY(mentions->isLogged());
        QVERIFY(!mentions->isLoading());
        QVERIFY(!mentions->isContextOpen());
    }

    // In the order of their time, those of a bouncer's history among the
    // others; each once; the newest kept
    void orderedAndKept()
    {
        start(false);
        server->send(":alice!a@alice.example PRIVMSG adrien :now");
        QTRY_COMPARE(mentions->results()->count(), 1);
        const Buffer *query = session->findBuffer(u"alice"_s);
        MessageLine older;
        older.time = QDateTime::currentDateTime().addSecs(-3600);
        older.kind = MessageModel::Message;
        older.sender = u"alice"_s;
        older.text = u"an hour ago"_s;
        mentions->add(u"test"_s, query, older);
        mentions->add(u"test"_s, query, older);
        QCOMPARE(rows(mentions), (QStringList{u"alice|alice|now"_s, u"alice|alice|an hour ago"_s}));
        MessageLine between = older;
        between.time = older.time.addSecs(60);
        between.text = u"between"_s;
        mentions->add(u"test"_s, query, between);
        QCOMPARE(rows(mentions),
                 (QStringList{u"alice|alice|now"_s, u"alice|alice|between"_s, u"alice|alice|an hour ago"_s}));
        // Not for the user: the user's own, a line of the channel that does
        // not mention them
        MessageLine own = between;
        own.self = true;
        mentions->add(u"test"_s, query, own);
        MessageLine chatting = between;
        chatting.text = u"chatting"_s;
        mentions->add(u"test"_s, channel(), chatting);
        chatting.highlight = true;
        mentions->add(u"test"_s, channel(), chatting);
        QCOMPARE(mentions->results()->count(), 4);
        QCOMPARE(rows(mentions).at(1), u"#adirc|alice|chatting"_s);

        for (int i = 1; i <= MentionList::Kept; ++i) {
            MessageLine l = older;
            l.time = older.time.addMSecs(i);
            l.text = u"line %1"_s.arg(i);
            mentions->add(u"test"_s, query, l);
        }
        QCOMPARE(mentions->results()->count(), MentionList::Kept);
        const QStringList kept = rows(mentions);
        QCOMPARE(kept.first(), u"alice|alice|now"_s);
        QCOMPARE(kept.last(), u"alice|alice|line 4"_s);
        // An older one goes at once
        MessageLine oldest = older;
        oldest.time = older.time.addDays(-1);
        oldest.text = u"yesterday"_s;
        mentions->add(u"test"_s, query, oldest);
        QCOMPARE(rows(mentions), kept);
    }

    // The newest from the logs, without those that came meanwhile twice;
    // after a restart, the same
    void readFromLogs()
    {
        start();
        receive();
        QCOMPARE(rows(mentions), received);
        QSignalSpy loading(mentions, &MentionList::loadingChanged);
        mentions->load();
        QVERIFY(mentions->isLoading());
        QTRY_VERIFY(!mentions->isLoading());
        QCOMPARE(loading.count(), 2);
        QCOMPARE(rows(mentions), received);
        mentions->load();
        QVERIFY(!mentions->isLoading());

        std::unique_ptr<MentionList> again(makeList(log));
        again->load();
        QTRY_VERIFY(!again->isLoading());
        QCOMPARE(rows(again.get()), received);
        QCOMPARE(again->results()->index(3).data(SearchResultModel::NetworkRole).toString(), u"Test network"_s);
        QCOMPARE(again->results()->index(3).data(SearchResultModel::BufferRole).toString(), u"#adirc"_s);
    }

    // A message deleted (draft/message-redaction): no longer listed, its
    // conversation open or not, nor read again from the logs
    void redacted()
    {
        start();
        connect(session, &IrcSession::messageRedacted, this, [this](const QString &conversation, const QString &msgid) {
            mentions->remove(session->logKey(), conversation, msgid);
        });
        server->send("@msgid=m1 :alice!a@alice.example PRIVMSG #adirc :adrien: a secret");
        server->send("@msgid=p1 :alice!a@alice.example PRIVMSG adrien :hello");
        server->send("@msgid=p2 :alice!a@alice.example PRIVMSG adrien :a private secret");
        sync("received");
        QCOMPARE(rows(mentions), (QStringList{u"alice|alice|a private secret"_s, u"alice|alice|hello"_s,
                                              u"#adirc|alice|adrien: a secret"_s}));
        server->send(":alice!a@alice.example REDACT #adirc m1");
        sync("channel");
        QCOMPARE(rows(mentions), (QStringList{u"alice|alice|a private secret"_s, u"alice|alice|hello"_s}));
        // Read again from the logs: deleted
        session->closeBuffer(channel());
        QVERIFY(!channel());
        server->send(":adrien!u@adrien.example JOIN #adirc");
        QTRY_VERIFY(channel());
        const MessageModel *model = channel()->messages();
        QTRY_VERIFY(model->rowOf(u"m1"_s) >= 0);
        const QModelIndex deleted = model->index(model->rowOf(u"m1"_s));
        QVERIFY(deleted.data(MessageModel::RedactedRole).toBool());
        QCOMPARE(deleted.data(MessageModel::HtmlRole).toString(), u"Message deleted"_s);
        QVERIFY(deleted.data(MessageModel::TextRole).toString().isEmpty());
        QCOMPARE(deleted.data(MessageModel::SenderRole).toString(), u"alice"_s);

        // Its conversation closed: the logs too
        session->closeBuffer(session->findBuffer(u"alice"_s));
        QVERIFY(!session->findBuffer(u"alice"_s));
        server->send(":alice!a@alice.example REDACT adrien p2 :oops");
        sync("private");
        QCOMPARE(rows(mentions), QStringList{u"alice|alice|hello"_s});
        std::unique_ptr<MentionList> again(makeList(log));
        again->load();
        QTRY_VERIFY(!again->isLoading());
        QCOMPARE(rows(again.get()), QStringList{u"alice|alice|hello"_s});
    }

    // Shown in its conversation when it is there
    void shownInItsConversation()
    {
        start();
        receive();
        QSignalSpy shown(mentions, &MentionList::lineRequested);
        mentions->show(3);
        QCOMPARE(shown.count(), 1);
        QCOMPARE(shown.at(0).at(0).value<Buffer *>(), channel());
        QCOMPARE(shown.at(0).at(2).toString(), u"alice"_s);
        QCOMPARE(shown.at(0).at(3).toString(), u"adrien: are you there?"_s);
        const QDateTime time = shown.at(0).at(1).toDateTime();
        const int row = channel()->messages()->rowOfLine(time, u"alice"_s, u"adrien: are you there?"_s);
        QVERIFY(row >= 0);
        QCOMPARE(channel()->messages()->data(channel()->messages()->index(row), MessageModel::TextRole).toString(),
                 u"adrien: are you there?"_s);
        QVERIFY(!mentions->isContextOpen());
        mentions->show(0);
        QCOMPARE(shown.count(), 2);
        QCOMPARE(shown.at(1).at(0).value<Buffer *>(), session->findBuffer(u"alice"_s));
        mentions->show(4);
        QCOMPARE(shown.count(), 2);
    }

    // No longer there: among the lines around it, from the logs
    void shownAmongItsLines()
    {
        start();
        receive();
        session->sendInput(channel(), u"/clear"_s);
        QCOMPARE(channel()->messages()->count(), 0);
        QSignalSpy shown(mentions, &MentionList::lineRequested);
        QSignalSpy context(mentions, &MentionList::contextChanged);
        mentions->show(3);
        QVERIFY(shown.isEmpty());
        QVERIFY(mentions->isContextOpen());
        QCOMPARE(mentions->contextRow(), -1);
        QCOMPARE(mentions->contextTitle(), u"#adirc — Test network"_s);
        QTRY_VERIFY(mentions->contextRow() >= 0);
        QCOMPARE(contextLine(mentions), u"adrien: are you there?"_s);
        QVERIFY(texts(mentions->context()).contains(u"just chatting"_s));

        // Its private conversation closed
        session->closeBuffer(session->findBuffer(u"alice"_s));
        QVERIFY(!session->findBuffer(u"alice"_s));
        mentions->show(1);
        QCOMPARE(mentions->contextRow(), -1);
        QCOMPARE(mentions->contextTitle(), u"alice — Test network"_s);
        QTRY_VERIFY(mentions->contextRow() >= 0);
        QCOMPARE(contextLine(mentions), u"a private notice"_s);
        QVERIFY(texts(mentions->context()).contains(u"my answer"_s));
        QVERIFY(shown.isEmpty());

        QSignalSpy opened(mentions, &MentionList::openRequested);
        mentions->openConversation(1);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.at(0).at(0).toString(), u"test"_s);
        QCOMPARE(opened.at(0).at(1).toString(), u"alice"_s);
        mentions->closeContext();
        QVERIFY(!mentions->isContextOpen());
        QCOMPARE(mentions->context()->count(), 0);
        mentions->closeContext();
        QVERIFY(context.count() > 0);
    }

    // Lines of the same time and sender (a paste, the history of a bouncer
    // to the second): each found by its text
    void sameTime()
    {
        start();
        server->send(":alice!a@alice.example PRIVMSG adrien :first");
        QTRY_VERIFY(session->findBuffer(u"alice"_s));
        Buffer *query = session->findBuffer(u"alice"_s);
        const QDateTime time = QDateTime::currentDateTime().addSecs(-10);
        for (const QString &text : {u"one"_s, u"two"_s, u"three"_s}) {
            MessageLine l;
            l.time = time;
            l.kind = MessageModel::Message;
            l.sender = u"alice"_s;
            l.text = text;
            query->addMessage(l);
        }
        QCOMPARE(rows(mentions).mid(1),
                 (QStringList{u"alice|alice|three"_s, u"alice|alice|two"_s, u"alice|alice|one"_s}));

        QSignalSpy shown(mentions, &MentionList::lineRequested);
        mentions->show(2);
        QCOMPARE(shown.count(), 1);
        QCOMPARE(shown.at(0).at(3).toString(), u"two"_s);
        const MessageModel *lines = query->messages();
        QCOMPARE(lines->data(lines->index(lines->rowOfLine(time, u"alice"_s, u"two"_s)), MessageModel::TextRole)
                     .toString(),
                 u"two"_s);

        session->closeBuffer(query);
        mentions->show(2);
        QTRY_VERIFY(mentions->contextRow() >= 0);
        QCOMPARE(contextLine(mentions), u"two"_s);
        mentions->show(3);
        QTRY_VERIFY(mentions->contextRow() >= 0);
        QCOMPARE(contextLine(mentions), u"one"_s);
    }

    // Without logs: those that came since adIRC started, and a mention no
    // longer in its conversation opens it
    void withoutLogs()
    {
        start(false);
        receive();
        QCOMPARE(rows(mentions), received);
        QVERIFY(!mentions->isLogged());
        mentions->load();
        QVERIFY(!mentions->isLoading());
        QCOMPARE(rows(mentions), received);

        session->closeBuffer(session->findBuffer(u"alice"_s));
        QSignalSpy opened(mentions, &MentionList::openRequested);
        mentions->show(0);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.at(0).at(1).toString(), u"alice"_s);
        QVERIFY(!mentions->isContextOpen());
    }

    // The links posted in a conversation: those of its lines here and of its
    // logs, each line once, every link of a line; those that come; the
    // filter; a message deleted; shown where it was said; another
    // conversation, one closed
    void links()
    {
        start();
        // Said two days ago: in the logs only
        LogEntry old;
        old.network = u"test"_s;
        old.buffer = u"#adirc"_s;
        old.time = QDateTime::currentDateTime().addDays(-2);
        old.kind = LogKind::Message;
        old.sender = u"dave"_s;
        old.text = u"an old one: www.old.example"_s;
        log->append(old);
        server->send("@msgid=l1 :alice!a@alice.example PRIVMSG #adirc :see https://a.example and ftp://b.example");
        server->send(":bob!b@bob.example PRIVMSG #adirc :no link here");
        server->send(":carol!c@carol.example PRIVMSG adrien :https://private.example");
        sync("said");

        std::unique_ptr<LinkList> links(makeList<LinkList>(log));
        connect(session, &IrcSession::messageAdded, links.get(),
                [&links](Buffer *b, const MessageLine &l) { links->add(b, l); });
        connect(session, &IrcSession::messageRedacted, links.get(),
                [this, &links](const QString &conversation, const QString &msgid) {
                    links->remove(session->logKey(), conversation, msgid);
                });
        QSignalSpy loading(links.get(), &LogLineList::loadingChanged);
        links->setBuffer(channel());
        QCOMPARE(links->buffer(), channel());
        // Those here at once, then those of the logs
        QCOMPARE(linkRows(links.get()), (QStringList{u"alice|https://a.example"_s, u"alice|ftp://b.example"_s}));
        QVERIFY(links->isLoading());
        QTRY_VERIFY(!links->isLoading());
        QCOMPARE(loading.count(), 2);
        const QStringList all = {u"alice|https://a.example"_s, u"alice|ftp://b.example"_s,
                                 u"dave|https://www.old.example"_s};
        QCOMPARE(linkRows(links.get()), all);
        QCOMPARE(links->total(), 3);
        QCOMPARE(links->results()->index(0).data(SearchResultModel::BufferRole).toString(), u"#adirc"_s);
        QCOMPARE(links->results()->index(0).data(SearchResultModel::NetworkRole).toString(), u"Test network"_s);

        // As they come, an action's too; not those of elsewhere
        server->send("@msgid=l2 :bob!b@bob.example PRIVMSG #adirc :\x01" "ACTION shares irc://c.example/#x\x01");
        server->send(":carol!c@carol.example PRIVMSG adrien :https://private2.example");
        sync("more");
        QCOMPARE(linkRows(links.get()).first(), u"bob|irc://c.example/#x"_s);
        QCOMPARE(links->total(), 4);

        // Filtered: by link, sender or message; those that come too
        links->setFilter(u"FTP"_s);
        QCOMPARE(linkRows(links.get()), QStringList{u"alice|ftp://b.example"_s});
        links->setFilter(u"dave"_s);
        QCOMPARE(linkRows(links.get()), QStringList{u"dave|https://www.old.example"_s});
        links->setFilter(u"shares"_s);
        QCOMPARE(linkRows(links.get()), QStringList{u"bob|irc://c.example/#x"_s});
        server->send(":dave!d@dave.example PRIVMSG #adirc :https://new.example");
        server->send(":erin!e@erin.example PRIVMSG #adirc :she shares http://shared.example");
        sync("filtered");
        QCOMPARE(linkRows(links.get()), (QStringList{u"erin|http://shared.example"_s, u"bob|irc://c.example/#x"_s}));
        QCOMPARE(links->total(), 6);
        links->setFilter(QString());
        QCOMPARE(links->results()->count(), 6);

        // Shown where it was said: here, or among the lines of the logs
        QSignalSpy requested(links.get(), &LogLineList::lineRequested);
        links->show(2); // bob's
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(2).toString(), u"bob"_s);
        QVERIFY(!links->isContextOpen());
        links->show(5); // dave's, of the logs only
        QVERIFY(links->isContextOpen());
        QTRY_VERIFY(links->contextRow() >= 0);
        QCOMPARE(contextLine(links.get()), u"an old one: www.old.example"_s);
        links->setFilter(u"x"_s);
        QVERIFY(!links->isContextOpen());
        links->setFilter(QString());

        // A message deleted: its links gone
        server->send(":alice!a@alice.example REDACT #adirc l1");
        sync("deleted");
        QCOMPARE(links->total(), 4);
        QVERIFY(!linkRows(links.get()).join(u' ').contains(u"alice|"_s));

        // Another conversation; one closed
        links->setBuffer(session->findBuffer(u"carol"_s));
        QCOMPARE(linkRows(links.get()), (QStringList{u"carol|https://private2.example"_s,
                                                     u"carol|https://private.example"_s}));
        QTRY_VERIFY(!links->isLoading());
        QCOMPARE(links->total(), 2);
        session->closeBuffer(session->findBuffer(u"carol"_s));
        QTRY_VERIFY(!links->buffer());
        QCOMPARE(links->results()->count(), 0);
        QCOMPARE(links->total(), 0);

        // Without logs: those here only
        std::unique_ptr<LinkList> unlogged(makeList<LinkList>(nullptr));
        unlogged->setBuffer(channel());
        QVERIFY(!unlogged->isLogged());
        QVERIFY(!unlogged->isLoading());
        QCOMPARE(linkRows(unlogged.get()), (QStringList{u"erin|http://shared.example"_s, u"dave|https://new.example"_s,
                                                       u"bob|irc://c.example/#x"_s}));
    }
};

QTEST_GUILESS_MAIN(TestMentions)
#include "tst_mentions.moc"
