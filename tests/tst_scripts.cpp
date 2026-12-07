// SPDX-License-Identifier: GPL-3.0-or-later
#include "buffer.h"
#include "fakeserver.h"
#include "ircsession.h"
#include "scriptmanager.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

// The scripts (ScriptManager) of a session against a scripted server: what
// their engine has, the events they hear, their commands, timers and what
// they keep, their errors, those that run too long
class TestScripts : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> dir;
    FakeServer *server = nullptr;
    IrcSession *session = nullptr;
    ScriptManager *scripts = nullptr;
    // The window the user is looking at; null: the server's console
    Buffer *current = nullptr;

    QString folder() const { return dir->filePath(u"scripts"_s); }
    QString settingsFile() const { return dir->filePath(u"adIRC.ini"_s); }

    void write(const QString &name, const QByteArray &source)
    {
        QDir().mkpath(folder());
        QFile file(QDir(folder()).filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(source);
    }

    // A script manager for the scripts of the folder, the window the user
    // looks at being `current` (none: the console of the first network)
    ScriptManager *makeManager(int timeLimit = ScriptManager::TimeLimitMs)
    {
        auto *manager = new ScriptManager(folder(), settingsFile(), this);
        manager->setTimeLimit(timeLimit);
        manager->setCurrentBuffer([this] { return current; });
        return manager;
    }

    // The scripts of the folder started, then the session connected as
    // adrien to the end of the welcome, in #adirc with alice and bob
    void start(int timeLimit = ScriptManager::TimeLimitMs)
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
        scripts = makeManager(timeLimit);
        scripts->addSession(session);
        scripts->start();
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
        QTRY_COMPARE(channel()->users()->count(), 3);
    }

    Buffer *channel() const { return session ? session->findBuffer(u"#adirc"_s) : nullptr; }

    // What came before was handled: the server's PING answered after it
    void sync(const QByteArray &token)
    {
        server->send(":srv PING :" + token);
        QTRY_VERIFY(server->sent("PONG " + token));
    }

    static QStringList texts(const Buffer *buffer)
    {
        QStringList out;
        const MessageModel *model = buffer->messages();
        for (int row = 0; row < model->rowCount(); ++row)
            out << model->data(model->index(row), MessageModel::TextRole).toString();
        return out;
    }

    // The lines of the window the user is looking at
    QStringList printed() const { return texts(current ? current : session->serverBuffer()); }
    bool wasPrinted(const QString &text) const { return printed().contains(text); }
    qsizetype printedStarting(const QString &start) const
    {
        const QStringList lines = printed();
        return std::count_if(lines.cbegin(), lines.cend(), [&](const QString &l) { return l.startsWith(start); });
    }

    QVariantMap scriptNamed(const QString &name) const
    {
        for (const QVariant &s : scripts->scripts()) {
            if (s.toMap().value(u"name"_s) == name)
                return s.toMap();
        }
        return {};
    }

private slots:
    void init()
    {
        dir = std::make_unique<QTemporaryDir>();
        QVERIFY(dir->isValid());
        server = new FakeServer;
        QVERIFY(server->port() > 0);
        current = nullptr;
    }

    void cleanup()
    {
        delete scripts;
        scripts = nullptr;
        delete session;
        session = nullptr;
        delete server;
        server = nullptr;
        dir.reset();
    }

    // Each script in an engine of its own, with adIRC's API and nothing
    // else: no files, no network, no QML, no bridge to adIRC as a global; no
    // promises, whose callbacks would run out of the watch on their time
    void sandbox()
    {
        write(u"sandbox.js"_s,
              "irc.print([typeof XMLHttpRequest, typeof Qt, typeof require, typeof print, typeof bridge, typeof gc,\n"
              "           typeof importScripts, typeof Promise, typeof console, typeof irc, typeof setTimeout,\n"
              "           typeof setInterval, typeof clearTimeout, typeof clearInterval].join(' '))\n"
              "irc = null\n"
              "irc.print('frozen ' + Object.isFrozen(irc) + ' ' + Object.isFrozen(irc.storage))\n"
              "var shared = 'sandbox'\n");
        write(u"second.js"_s, "irc.print('second ' + typeof shared)\n");
        start();
        QVERIFY(wasPrinted(u"undefined undefined undefined undefined undefined undefined undefined undefined object "
                           "object function function function function"_s));
        QVERIFY(wasPrinted(u"frozen true true"_s));
        // Its own globals: not those of another script
        QVERIFY(wasPrinted(u"second undefined"_s));
        QCOMPARE(scriptNamed(u"sandbox.js"_s).value(u"running"_s).toBool(), true);
        QCOMPARE(scriptNamed(u"second.js"_s).value(u"running"_s).toBool(), true);
    }

    // What the others say, in a channel or in private, with what is known
    // of it; never our own messages, nor those of the ignored, nor the
    // server's history
    void messages()
    {
        write(u"bot.js"_s,
              "irc.on('message', e => {\n"
              "    if (e.text === '!hello')\n"
              "        e.reply('Hello ' + e.nick + ' in ' + (e.channel || 'private'))\n"
              "    else if (e.text === '!where')\n"
              "        irc.print(['where', e.network.name, e.target, e.window, e.private, e.highlight,\n"
              "                   e.time instanceof Date, e.user, e.host, e.server, e.action].join('|'))\n"
              "    else if (e.action)\n"
              "        irc.print('action ' + e.nick + ' ' + e.text + ' ' + e.window)\n"
              "    else if (e.highlight)\n"
              "        irc.print('highlight ' + e.text)\n"
              "})\n");
        start();
        QVERIFY(session->addIgnores({u"carol!*@*"_s}) == 1);

        server->send(":alice!a@alice.example PRIVMSG #adirc :!hello");
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :Hello alice in #adirc"));
        server->send(":bob!b@bob.example PRIVMSG adrien :!hello");
        QTRY_VERIFY(server->sent("PRIVMSG bob :Hello bob in private"));
        server->send(":alice!a@alice.example PRIVMSG #adirc :!where");
        QTRY_VERIFY(wasPrinted(u"where|127.0.0.1|#adirc|#adirc|false|false|true|a|alice.example|false|false"_s));
        server->send(":bob!b@bob.example PRIVMSG adrien :!where");
        QTRY_VERIFY(wasPrinted(u"where|127.0.0.1|adrien|bob|true|false|true|b|bob.example|false|false"_s));
        server->send(":alice!a@alice.example PRIVMSG #adirc :\x01" "ACTION waves\x01");
        QTRY_VERIFY(wasPrinted(u"action alice waves #adirc"_s));
        server->send(":alice!a@alice.example PRIVMSG #adirc :adrien: are you there?");
        QTRY_VERIFY(wasPrinted(u"highlight adrien: are you there?"_s));

        // Ours (sent back by the server, or from another device of ours),
        // the ignored, the past
        server->send(":adrien!u@adrien.example PRIVMSG #adirc :!hello");
        server->send(":carol!c@carol.example PRIVMSG #adirc :!hello");
        server->send(":srv BATCH +h1 chathistory #adirc");
        server->send("@batch=h1;time=2026-01-01T00:00:00.000Z :dave!d@dave.example PRIVMSG #adirc :!hello");
        server->send(":srv BATCH -h1");
        sync("messages");
        QCOMPARE(server->lines.filter(u"Hello"_s).size(), 2);
    }

    // The other events, with what is known of them
    void events()
    {
        write(u"events.js"_s,
              "function note(...words) { irc.print(words.join('|')) }\n"
              "irc.on('join', e => note('join', e.nick, e.channel, e.self, e.account, e.realName, e.user, e.host))\n"
              "irc.on('part', e => note('part', e.nick, e.channel, e.reason, e.self))\n"
              "irc.on('quit', e => note('quit', e.nick, e.reason, e.channels.join(','), e.netsplit))\n"
              "irc.on('nick', e => note('nick', e.nick, e.newNick, e.channels.join(','), e.self))\n"
              "irc.on('kick', e => note('kick', e.nick, e.kicked, e.channel, e.reason, e.kickedSelf))\n"
              "irc.on('topic', e => note('topic', e.nick, e.channel, e.topic))\n"
              "irc.on('mode', e => note('mode', e.nick, e.target, e.channel, e.modes, e.args.join(',')))\n"
              "irc.on('invite', e => note('invite', e.nick, e.channel))\n"
              "irc.on('notice', e => note('notice', e.nick, e.target, e.text, e.server, e.window))\n"
              "irc.on('ctcp', e => { note('ctcp', e.nick, e.target, e.command, e.args); e.reply('pong') })\n");
        // What it shows comes after what adIRC shows of it
        write(u"order.js"_s,
              "irc.on('join', e => { if (!e.self) e.network.print('heard the join of ' + e.nick, e.channel) })\n");
        start();
        // Our own arrival in #adirc: the scripts were loaded before the
        // connection
        QVERIFY(wasPrinted(u"join|adrien|#adirc|true|||u|adrien.example"_s));

        server->send(":carol!c@carol.example JOIN #adirc");
        QTRY_VERIFY(wasPrinted(u"join|carol|#adirc|false|||c|carol.example"_s));
        const QStringList shown = texts(channel());
        QVERIFY(shown.indexOf(u"carol (c@carol.example) has joined"_s) >= 0);
        QCOMPARE(shown.indexOf(u"heard the join of carol"_s), shown.indexOf(u"carol (c@carol.example) has joined"_s) + 1);
        server->send(":dave!d@dave.example JOIN #adirc dave_account :Dave \x02Real\x02");
        QTRY_VERIFY(wasPrinted(u"join|dave|#adirc|false|dave_account|Dave Real|d|dave.example"_s));
        server->send(":carol!c@carol.example PART #adirc :bye");
        QTRY_VERIFY(wasPrinted(u"part|carol|#adirc|bye|false"_s));
        server->send(":alice!a@alice.example NICK alicia");
        QTRY_VERIFY(wasPrinted(u"nick|alice|alicia|#adirc|false"_s));
        server->send(":bob!b@bob.example QUIT :Quit: later");
        QTRY_VERIFY(wasPrinted(u"quit|bob|Quit: later|#adirc|false"_s));
        server->send(":alicia!a@alice.example KICK #adirc dave :spam");
        QTRY_VERIFY(wasPrinted(u"kick|alicia|dave|#adirc|spam|false"_s));
        server->send(":alicia!a@alice.example TOPIC #adirc :A new topic");
        QTRY_VERIFY(wasPrinted(u"topic|alicia|#adirc|A new topic"_s));
        server->send(":alicia!a@alice.example MODE #adirc +b *!*@spam.example");
        QTRY_VERIFY(wasPrinted(u"mode|alicia|#adirc|#adirc|+b|*!*@spam.example"_s));
        server->send(":adrien MODE adrien +i");
        QTRY_VERIFY(wasPrinted(u"mode|adrien|adrien||+i|"_s));
        server->send(":eve!e@eve.example INVITE adrien #secret");
        QTRY_VERIFY(wasPrinted(u"invite|eve|#secret"_s));
        server->send(":eve!e@eve.example NOTICE adrien :psst");
        QTRY_VERIFY(wasPrinted(u"notice|eve|adrien|psst|false|"_s));
        server->send(":srv NOTICE adrien :*** Server notice");
        QTRY_VERIFY(wasPrinted(u"notice|srv|adrien|*** Server notice|true|"_s));
        server->send(":eve!e@eve.example PRIVMSG adrien :\x01PING 123\x01");
        QTRY_VERIFY(wasPrinted(u"ctcp|eve|adrien|PING|123"_s));
        // adIRC's answer, then the script's
        QTRY_VERIFY(server->sent("NOTICE eve :\x01PING 123\x01"));
        QTRY_VERIFY(server->sent("NOTICE eve :\x01PING pong\x01"));

        // Ours
        server->send(":adrien!u@adrien.example JOIN #other");
        QTRY_VERIFY(wasPrinted(u"join|adrien|#other|true|||u|adrien.example"_s));
        server->send(":alicia!a@alice.example KICK #other adrien :out");
        QTRY_VERIFY(wasPrinted(u"kick|alicia|adrien|#other|out|true"_s));
        server->send(":adrien!u@adrien.example NICK adrien2");
        QTRY_VERIFY(wasPrinted(u"nick|adrien|adrien2|#adirc|true"_s));
        // The ignored are not heard
        QVERIFY(session->addIgnores({u"eve!*@*"_s}) == 1);
        server->send(":eve!e@eve.example INVITE adrien2 #again");
        server->send(":eve!e@eve.example NOTICE adrien2 :again");
        sync("events");
        QVERIFY(!wasPrinted(u"invite|eve|#again"_s));
        QVERIFY(!wasPrinted(u"notice|eve|adrien2|again|false|"_s));
    }

    // Connected, disconnected; their commands work without a connection
    void connection()
    {
        write(u"conn.js"_s,
              "irc.on('connect', e => irc.print('connected ' + e.network.nick + ' ' + e.network.connected))\n"
              "irc.on('disconnect', e => irc.print('disconnected ' + e.network.connected))\n"
              "irc.command('still', e => e.print('still here ' + e.network.connected))\n");
        start();
        QVERIFY(wasPrinted(u"connected adrien true"_s));
        delete server;
        server = nullptr;
        QTRY_VERIFY(wasPrinted(u"disconnected false"_s));
        session->sendInput(session->serverBuffer(), u"/still"_s);
        QVERIFY(wasPrinted(u"still here false"_s));
    }

    // Every line, but not the login, nor our own passwords sent back
    void raw()
    {
        write(u"raw.js"_s,
              "irc.on('raw', e => {\n"
              "    if (e.command !== 'PING')\n"
              "        irc.print('raw ' + e.command + ' ' + e.params.join(',') + ' ' + e.nick + ' ' + e.line)\n"
              "})\n");
        start();
        server->send(":srv 372 adrien :- the motd");
        QTRY_VERIFY(wasPrinted(u"raw 372 adrien,- the motd srv :srv 372 adrien :- the motd"_s));
        server->send("AUTHENTICATE +");
        server->send(":adrien!u@adrien.example PRIVMSG NickServ :IDENTIFY secret-password");
        server->send(":adrien!u@adrien.example NOTICE NickServ :identify secret-password");
        sync("raw");
        QCOMPARE(printedStarting(u"raw AUTHENTICATE"_s), 0);
        for (const QString &line : printed()) {
            if (line.startsWith(u"raw "_s))
                QVERIFY2(!line.contains(u"secret-password"_s), qPrintable(line));
        }
        // The others' messages
        server->send(":alice!a@alice.example PRIVMSG #adirc :hi");
        QTRY_VERIFY(wasPrinted(u"raw PRIVMSG #adirc,hi alice :alice!a@alice.example PRIVMSG #adirc hi"_s));
    }

    // Commands added by the scripts: typed, run by other commands, listed;
    // not adIRC's own nor another script's
    void commands()
    {
        write(u"bad.js"_s, "irc.command('JOIN', () => {})\n");
        write(u"cmd.js"_s,
              "irc.command('hello', e => e.reply('Hello ' + e.argv.join('+') + ' from ' + e.window),\n"
              "            { usage: '<who>', description: 'Says hello' })\n"
              "irc.command('/Where', e => e.print(['where', e.network.name, e.window, e.channel, e.args].join('|')))\n"
              "irc.command('rejoin', e => e.network.execute('/join #other'))\n"
              "irc.command('again', e => irc.execute('/scripts reload'))\n"
              "irc.command('loop', e => e.network.execute('/loop'))\n");
        write(u"dup.js"_s, "irc.command('hello', () => {})\n");
        start();
        QCOMPARE(scriptNamed(u"bad.js"_s).value(u"running"_s).toBool(), false);
        QCOMPARE(scriptNamed(u"bad.js"_s).value(u"error"_s).toString(), u"Line 1: Error: /join is a command of adIRC."_s);
        QCOMPARE(scriptNamed(u"dup.js"_s).value(u"error"_s).toString(),
                 u"Line 1: Error: /hello is already a command of cmd.js."_s);
        QCOMPARE(scripts->commandNames(), QStringList({u"again"_s, u"hello"_s, u"loop"_s, u"rejoin"_s, u"where"_s}));
        const QVariantMap hello = scripts->commands().at(1).toMap();
        QCOMPARE(hello.value(u"name"_s).toString(), u"hello"_s);
        QCOMPARE(hello.value(u"usage"_s).toString(), u"<who>"_s);
        QCOMPARE(hello.value(u"text"_s).toString(), u"Says hello"_s);
        QCOMPARE(hello.value(u"script"_s).toString(), u"cmd.js"_s);

        session->sendInput(channel(), u"/hello a  b"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :Hello a+b from #adirc"));
        session->sendInput(session->serverBuffer(), u"/WHERE x  y"_s);
        QVERIFY(wasPrinted(u"where|127.0.0.1|||x  y"_s));
        session->sendInput(channel(), u"/rejoin"_s);
        QTRY_VERIFY(server->sent("JOIN #other"));
        session->sendInput(session->serverBuffer(), u"/again"_s);
        QVERIFY(wasPrinted(u"A script cannot load the scripts again."_s));
        session->sendInput(session->serverBuffer(), u"/loop"_s);
        QVERIFY(wasPrinted(u"cmd.js: Too many commands of scripts run one inside another (10 at most)."_s));
        QCOMPARE(scriptNamed(u"cmd.js"_s).value(u"running"_s).toBool(), true);
        session->sendInput(channel(), u"/hello again"_s);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :Hello again from #adirc"));

        session->sendInput(session->serverBuffer(), u"/help"_s);
        QVERIFY(wasPrinted(u"Commands of the scripts: /again /hello /loop /rejoin /where"_s));
        session->sendInput(session->serverBuffer(), u"/scripts"_s);
        QVERIFY(wasPrinted(u"Scripts in %1:"_s.arg(QDir::toNativeSeparators(folder()))));
        // With its last error
        QCOMPARE(printedStarting(u"  cmd.js — running · commands: /again /hello /loop /rejoin /where · Too many"_s), 1);
        QVERIFY(wasPrinted(u"  bad.js — stopped · Line 1: Error: /join is a command of adIRC."_s));
        // Not a command any more once stopped: sent to the server
        scripts->setEnabled(u"cmd.js"_s, false);
        session->sendInput(channel(), u"/hello"_s);
        QTRY_VERIFY(server->sent("HELLO"));
    }

    // Timers: once, again and again, cancelled
    void timers()
    {
        write(u"timers.js"_s,
              "let count = 0\n"
              "setTimeout((a, b) => irc.print('timeout ' + a + b), 50, 'x', 'y')\n"
              "clearTimeout(setTimeout(() => irc.print('cancelled'), 30))\n"
              "const interval = setInterval(() => {\n"
              "    irc.print('tick ' + ++count)\n"
              "    if (count === 3)\n"
              "        clearInterval(interval)\n"
              "}, 20)\n");
        start();
        QTRY_VERIFY(wasPrinted(u"timeout xy"_s));
        QTRY_VERIFY(wasPrinted(u"tick 3"_s));
        QTest::qWait(200);
        QVERIFY(!wasPrinted(u"tick 4"_s));
        QVERIFY(!wasPrinted(u"cancelled"_s));
    }

    // A script that runs too long is stopped, the others go on
    void timeLimit()
    {
        write(u"fast.js"_s, "irc.command('fast', e => e.print('fast'))\n");
        // What it throws runs too: its message
        write(u"getter.js"_s,
              "const e = new Error('never')\n"
              "Object.defineProperty(e, 'message', { get() { while (true) {} } })\n"
              "throw e\n");
        write(u"loading.js"_s, "while (true) {}\n");
        write(u"slow.js"_s, "irc.command('spin', () => { while (true) {} })\n");
        QElapsedTimer started;
        started.start();
        start(300);
        QCOMPARE(scriptNamed(u"loading.js"_s).value(u"running"_s).toBool(), false);
        QCOMPARE(scriptNamed(u"loading.js"_s).value(u"error"_s).toString(),
                 u"Stopped: it ran for more than 1 s at once."_s);
        QCOMPARE(scriptNamed(u"getter.js"_s).value(u"running"_s).toBool(), false);
        QCOMPARE(scriptNamed(u"getter.js"_s).value(u"error"_s).toString(),
                 u"Stopped: it ran for more than 1 s at once."_s);
        QCOMPARE(scriptNamed(u"slow.js"_s).value(u"running"_s).toBool(), true);

        QElapsedTimer spinning;
        spinning.start();
        session->sendInput(session->serverBuffer(), u"/spin"_s);
        QVERIFY(spinning.elapsed() < 3000);
        QCOMPARE(scriptNamed(u"slow.js"_s).value(u"running"_s).toBool(), false);
        QVERIFY(wasPrinted(u"slow.js: Stopped: it ran for more than 1 s at once."_s));
        session->sendInput(session->serverBuffer(), u"/fast"_s);
        QVERIFY(wasPrinted(u"fast"_s));
        // Stopped: /spin is not a command any more
        session->sendInput(session->serverBuffer(), u"/spin"_s);
        QTRY_VERIFY(server->sent("SPIN"));
    }

    // An exception: shown with its line, once a minute; the other handlers
    // and the next events go on
    void exceptions()
    {
        write(u"oops.js"_s,
              "irc.on('message', e => {\n"
              "    if (e.text === 'boom') throw new Error('boom')\n"
              "    irc.print('heard ' + e.text)\n"
              "})\n"
              "irc.on('message', e => irc.print('second ' + e.text))\n");
        write(u"syntax.js"_s, "irc.on('message', e => {\n    irc.print(\n");
        write(u"throws.js"_s, "const a = 1\nnull.x\n");
        write(u"plain.js"_s, "\nthrow 'plain'\n");
        write(u"kept.js"_s, "var lastError\nlastError = new Error('kept, not thrown')\n");
        write(u"unknown.js"_s, "\nirc.on('nothing', () => {})\n");
        start();
        QCOMPARE(scriptNamed(u"syntax.js"_s).value(u"running"_s).toBool(), false);
        QVERIFY(scriptNamed(u"syntax.js"_s).value(u"error"_s).toString().contains(u"SyntaxError"_s));
        QCOMPARE(scriptNamed(u"throws.js"_s).value(u"running"_s).toBool(), false);
        QVERIFY2(scriptNamed(u"throws.js"_s).value(u"error"_s).toString().startsWith(u"Line 2: TypeError"_s),
                 qPrintable(scriptNamed(u"throws.js"_s).value(u"error"_s).toString()));
        QVERIFY(printedStarting(u"throws.js, line 2: TypeError"_s) == 1);
        QCOMPARE(scriptNamed(u"plain.js"_s).value(u"running"_s).toBool(), false);
        QCOMPARE(scriptNamed(u"plain.js"_s).value(u"error"_s).toString(), u"Line 2: Uncaught plain"_s);
        QCOMPARE(scriptNamed(u"kept.js"_s).value(u"running"_s).toBool(), true);
        QCOMPARE(scriptNamed(u"kept.js"_s).value(u"error"_s).toString(), QString());
        QCOMPARE(scriptNamed(u"unknown.js"_s).value(u"error"_s).toString(),
                 u"Line 2: TypeError: irc.on: there is no event \"nothing\" (message, notice, ctcp, join, part, quit, "
                 "kick, nick, topic, mode, invite, connect, disconnect, raw, unload)"_s);

        server->send(":alice!a@alice.example PRIVMSG #adirc :boom");
        QTRY_VERIFY(wasPrinted(u"oops.js, line 2: Error: boom"_s));
        QTRY_VERIFY(wasPrinted(u"second boom"_s));
        server->send(":alice!a@alice.example PRIVMSG #adirc :boom");
        server->send(":alice!a@alice.example PRIVMSG #adirc :fine");
        QTRY_VERIFY(wasPrinted(u"heard fine"_s));
        QCOMPARE(printed().count(u"oops.js, line 2: Error: boom"_s), 1);
        QCOMPARE(printed().count(u"second boom"_s), 2);
        QCOMPARE(scriptNamed(u"oops.js"_s).value(u"error"_s).toString(), u"Line 2: Error: boom"_s);
        QCOMPARE(scriptNamed(u"oops.js"_s).value(u"running"_s).toBool(), true);
    }

    // What a script knows of the networks and of the window the user is
    // looking at
    void networks()
    {
        write(u"net.js"_s,
              "irc.command('net', e => {\n"
              "    const n = irc.networks[0]\n"
              "    e.print([irc.networks.length, n.id, n.name, n.host, n.port > 0, n.tls, n.nick, n.connected,\n"
              "             n.channels.join(','), n.users('#adirc').map(u => u.prefix + u.nick).join(','),\n"
              "             n.isChannel('#x'), n.isChannel('x'), irc.network(n.name) === n, irc.network('nope'),\n"
              "             irc.current.window, irc.current.type, irc.current.network === n, irc.script,\n"
              "             typeof irc.version, JSON.stringify(n.users('#nowhere'))].join('|'))\n"
              "})\n");
        start();
        current = channel();
        session->sendInput(channel(), u"/net"_s);
        QVERIFY2(wasPrinted(u"1|test|127.0.0.1|127.0.0.1|true|false|adrien|true|#adirc|@adrien,+bob,alice|true|false|"
                            "true||#adirc|channel|true|net.js|string|[]"_s),
                 qPrintable(printed().join(u'\n')));
    }

    // Saying, sending, running and showing things
    void actions()
    {
        write(u"say.js"_s,
              "irc.command('talk', e => {\n"
              "    const n = e.network\n"
              "    n.say('#adirc', 'one\\ntwo')\n"
              "    n.action('#adirc', 'waves')\n"
              "    n.notice('alice', 'psst')\n"
              "    n.ctcp('alice', 'version')\n"
              "    n.send('MODE #adirc +m')\n"
              "    irc.print('refused ' + n.send('A\\r\\nB') + ' ' + n.say('#adirc', ''))\n"
              "    try { n.say('a b', 'x') } catch (error) { irc.print('not a target: ' + error.name) }\n"
              "    n.join('#more', 'key')\n"
              "    n.part('#more', 'see you')\n"
              "    n.print('in the console')\n"
              "    n.print('in the channel', '#adirc')\n"
              "    n.print('nowhere', '#nowhere')\n"
              "    irc.execute('hi from the window')\n"
              "    console.log('logged', { a: 1 }, [2])\n"
              "    console.error('wrong')\n"
              "})\n");
        start();
        current = channel();
        session->sendInput(channel(), u"/talk"_s);
        QTRY_VERIFY(server->sent("PART #more :see you"));
        QVERIFY(server->sent("PRIVMSG #adirc one"));
        QVERIFY(server->sent("PRIVMSG #adirc two"));
        QVERIFY(server->sent("PRIVMSG #adirc :\x01" "ACTION waves\x01"));
        QVERIFY(server->sent("NOTICE alice psst"));
        QVERIFY(server->sent("PRIVMSG alice :\x01" "VERSION\x01"));
        QVERIFY(server->sent("MODE #adirc +m"));
        QVERIFY(server->sent("JOIN #more key"));
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :hi from the window"));
        QVERIFY(!server->sent("A"));
        QVERIFY(!server->sent("AB"));
        QVERIFY(wasPrinted(u"refused false false"_s));
        QVERIFY(wasPrinted(u"not a target: TypeError"_s));
        // Shown as typed, where they belong
        QVERIFY(texts(channel()).contains(u"one"_s));
        QVERIFY(texts(channel()).contains(u"in the channel"_s));
        QVERIFY(texts(session->serverBuffer()).contains(u"in the console"_s));
        QVERIFY(texts(session->serverBuffer()).contains(u"nowhere"_s));
        QVERIFY(wasPrinted(u"say.js: logged {\"a\":1} [2]"_s));
        QVERIFY(wasPrinted(u"say.js: wrong"_s));
    }

    // What a script keeps, from one start to the next
    void storage()
    {
        write(u"keep.js"_s,
              "const n = irc.storage.get('count', 0) + 1\n"
              "irc.storage.set('count', n)\n"
              "irc.storage.set('list', [1, 'two', { three: 3 }])\n"
              "irc.print('count ' + n + ' ' + JSON.stringify(irc.storage.get('list')) + ' '\n"
              "          + irc.storage.keys().join(','))\n"
              "try { irc.storage.set('big', 'x'.repeat(1100000)) } catch (e) { irc.print('refused ' + e.name) }\n"
              "try { irc.storage.set('f', () => 1) } catch (e) { irc.print('refused ' + e.name) }\n"
              "irc.storage.set('gone', 1)\n"
              "irc.storage.remove('gone')\n"
              "irc.print('missing ' + irc.storage.get('nothing') + ' ' + irc.storage.get('gone', 'fallback'))\n");
        start();
        QVERIFY(wasPrinted(u"count 1 [1,\"two\",{\"three\":3}] count,list"_s));
        QVERIFY(wasPrinted(u"refused RangeError"_s));
        QVERIFY(wasPrinted(u"refused TypeError"_s));
        QVERIFY(wasPrinted(u"missing undefined fallback"_s));
        scripts->reload();
        QVERIFY(wasPrinted(u"count 2 [1,\"two\",{\"three\":3}] count,list"_s));
        scripts->stop();
        QFile file(QDir(folder()).filePath(u"data/keep.json"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(kept.value(u"count"_s).toInt(), 2);
        QCOMPARE(kept.keys(), QStringList({u"count"_s, u"list"_s}));
    }

    // Turned off: stopped, and not loaded at the next start; its "unload"
    // handlers called when it stops
    void enabling()
    {
        write(u"on.js"_s,
              "irc.command('on', e => e.print('on'))\n"
              "irc.on('unload', () => irc.networks[0].say('#adirc', 'bye'))\n");
        start();
        session->sendInput(session->serverBuffer(), u"/on"_s);
        QVERIFY(wasPrinted(u"on"_s));
        scripts->setEnabled(u"on.js"_s, false);
        QTRY_VERIFY(server->sent("PRIVMSG #adirc bye"));
        QCOMPARE(scriptNamed(u"on.js"_s).value(u"running"_s).toBool(), false);
        QCOMPARE(scriptNamed(u"on.js"_s).value(u"enabled"_s).toBool(), false);
        QCOMPARE(QSettings(settingsFile(), QSettings::IniFormat).value(u"scripts/disabled"_s).toStringList(),
                 QStringList{u"on.js"_s});
        session->sendInput(session->serverBuffer(), u"/on"_s);
        QTRY_VERIFY(server->sent("ON"));

        std::unique_ptr<ScriptManager> again(makeManager());
        again->start();
        QCOMPARE(again->scripts().size(), 1);
        QCOMPARE(again->scripts().at(0).toMap().value(u"running"_s).toBool(), false);
        again.reset();

        scripts->setEnabled(u"on.js"_s, true);
        QCOMPARE(scriptNamed(u"on.js"_s).value(u"running"_s).toBool(), true);
        QVERIFY(!QSettings(settingsFile(), QSettings::IniFormat).contains(u"scripts/disabled"_s));
        // Loaded again: its unload handlers first
        server->lines.clear();
        scripts->reload();
        QTRY_VERIFY(server->sent("PRIVMSG #adirc bye"));
        QCOMPARE(scriptNamed(u"on.js"_s).value(u"running"_s).toBool(), true);
    }

    // The example of the README (Scripts)
    void readmeExample()
    {
        write(u"bonjour.js"_s,
              "// Répond à !bonjour, accueille ceux qui arrivent dans #adirc, compte les bonjours\n"
              "let bonjours = irc.storage.get(\"bonjours\", 0)\n"
              "\n"
              "irc.on(\"message\", e => {\n"
              "    if (e.text === \"!bonjour\") {\n"
              "        irc.storage.set(\"bonjours\", ++bonjours)\n"
              "        e.reply(\"Bonjour \" + e.nick + \" ! (\" + bonjours + \" depuis le début)\")\n"
              "    }\n"
              "})\n"
              "\n"
              "irc.on(\"join\", e => {\n"
              "    if (!e.self && e.channel === \"#adirc\")\n"
              "        setTimeout(() => e.network.say(e.channel, \"Bienvenue \" + e.nick), 2000)\n"
              "})\n"
              "\n"
              "irc.command(\"bonjours\", e => e.print(bonjours + \" bonjours\"), { description: \"Le nombre de bonjours\" })\n");
        start();
        server->send(":alice!a@alice.example PRIVMSG #adirc :!bonjour");
        QTRY_VERIFY(server->lines.contains(u"PRIVMSG #adirc :Bonjour alice ! (1 depuis le début)"_s));
        server->send(":carol!c@carol.example JOIN #adirc");
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("PRIVMSG #adirc :Bienvenue carol"), 4000);
        session->sendInput(channel(), u"/bonjours"_s);
        QVERIFY(texts(channel()).contains(u"1 bonjours"_s));
        scripts->reload();
        server->send(":bob!b@bob.example PRIVMSG #adirc :!bonjour");
        QTRY_VERIFY(server->lines.contains(u"PRIVMSG #adirc :Bonjour bob ! (2 depuis le début)"_s));
    }

    // No scripts: said where to put them
    void none()
    {
        start();
        QVERIFY(scripts->scripts().isEmpty());
        session->sendInput(session->serverBuffer(), u"/scripts"_s);
        QVERIFY(wasPrinted(u"No scripts: put .js files in %1, then /scripts reload."_s
                               .arg(QDir::toNativeSeparators(folder()))));
        write(u"late.js"_s, "irc.print('late')\n");
        session->sendInput(session->serverBuffer(), u"/scripts reload"_s);
        QVERIFY(wasPrinted(u"late"_s));
        QVERIFY(wasPrinted(u"Scripts loaded again: 1 running."_s));
    }
};

QTEST_GUILESS_MAIN(TestScripts)
#include "tst_scripts.moc"
