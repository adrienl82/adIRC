// SPDX-License-Identifier: GPL-3.0-or-later
#include "hexchatlog.h"
#include "logstore.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

namespace {

const QStringList kOwn = {QStringLiteral("[a]drien"), QStringLiteral("[a]drien_")};

struct Parsed
{
    int kind;
    QString sender;
    QString text;
    QDateTime time;
    bool self;
    bool highlight;
};

// Two passes over the lines, like the import
QList<Parsed> parseAll(const QString &buffer, const QStringList &lines)
{
    HexChatLogParser parser(buffer, kOwn);
    for (const QString &l : lines)
        parser.learn(l);
    parser.rewind();
    QList<Parsed> out;
    HexChatLogParser::Line line;
    for (const QString &l : lines) {
        if (parser.parse(l, line))
            out.append({line.kind, line.sender, line.text, line.time, line.self, line.highlight});
    }
    return out;
}

QStringList texts(const QList<Parsed> &lines)
{
    QStringList out;
    for (const Parsed &p : lines)
        out << p.text;
    return out;
}

QDateTime at(int y, int mo, int d, int h, int mi, int s)
{
    return QDateTime(QDate(y, mo, d), QTime(h, mi, s));
}

void write(const QString &path, const QStringList &lines, bool append = false)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(append ? QIODevice::Append : QIODevice::WriteOnly));
    for (const QString &l : lines)
        f.write(l.toUtf8() + "\n");
}

} // namespace

class TestHexChatLog : public QObject
{
    Q_OBJECT

private slots:
    void englishEvents()
    {
        const QList<Parsed> lines = parseAll(QStringLiteral("#chan"), {
            QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:46:58 2024"),
            QString(),
            QStringLiteral("Aug 06 17:46:57 *\tNow talking on #chan"),
            QStringLiteral("Aug 06 17:47:00 *\tbob (~bob@example.org) has joined"),
            QStringLiteral("Aug 06 17:47:01 <@bob>\thello world"),
            QStringLiteral("Aug 06 17:47:02 <[a]drien>\thi bob"),
            QStringLiteral("Aug 06 17:47:03 *\tbob waves at [a]drien"),
            QStringLiteral("Aug 06 17:47:04 *\tbob is now known as bobby"),
            QStringLiteral("Aug 06 17:47:05 *\tChanServ gives channel operator status to bobby"),
            QStringLiteral("Aug 06 17:47:06 *\tbobby sets ban on *!*@bad.example"),
            QStringLiteral("Aug 06 17:47:07 *\tbobby has kicked troll from #chan (go away)"),
            QStringLiteral("Aug 06 17:47:08 *\tbobby has changed the topic to: new topic"),
            QStringLiteral("Aug 06 17:47:09 *\tbobby (~bob@example.org) has left (bye (for now))"),
            QStringLiteral("Aug 06 17:47:10 *\tcarol has quit (Ping timeout: 260 seconds)"),
            QStringLiteral("Aug 06 17:47:11 *\tdave has quit"),
            QStringLiteral("Aug 06 17:47:12 *\tirc.example.org sets mode +n on #chan"),
            QStringLiteral("Aug 06 17:47:13 *\t[a]drien sets mode +r on [a]drien"),
            QStringLiteral("Aug 06 17:47:14 *\tYou are now known as [a]drien__"),
            QStringLiteral("Aug 06 17:47:15 <[a]drien__>\tstill me"),
        });
        QCOMPARE(texts(lines), (QStringList{
            QStringLiteral("You have joined #chan"),
            QStringLiteral("bob (~bob@example.org) has joined"),
            QStringLiteral("hello world"),
            QStringLiteral("hi bob"),
            QStringLiteral("waves at [a]drien"),
            QStringLiteral("bob is now known as bobby"),
            QStringLiteral("ChanServ sets mode +o bobby"),
            QStringLiteral("bobby sets mode +b *!*@bad.example"),
            QStringLiteral("troll was kicked by bobby (go away)"),
            QStringLiteral("bobby changed the topic to: new topic"),
            QStringLiteral("bobby has left (bye (for now))"),
            QStringLiteral("carol has quit (Ping timeout: 260 seconds)"),
            QStringLiteral("dave has quit"),
            QStringLiteral("irc.example.org sets mode +n"),
            QStringLiteral("You are now known as [a]drien__"),
            QStringLiteral("still me"),
        }));
        QCOMPARE(lines.at(0).kind, int(LogKind::Join));
        QCOMPARE(lines.at(0).sender, QStringLiteral("[a]drien"));
        QCOMPARE(lines.at(0).time, at(2024, 8, 6, 17, 46, 57));
        QCOMPARE(lines.at(2).kind, int(LogKind::Message));
        QCOMPARE(lines.at(2).sender, QStringLiteral("bob")); // without the mode
        QVERIFY(!lines.at(2).self);
        QVERIFY(lines.at(3).self);
        QCOMPARE(lines.at(4).kind, int(LogKind::Action));
        QCOMPARE(lines.at(4).sender, QStringLiteral("bob"));
        QVERIFY(lines.at(4).highlight);
        QCOMPARE(lines.at(5).kind, int(LogKind::Nick));
        QCOMPARE(lines.at(5).sender, QStringLiteral("bobby"));
        QCOMPARE(lines.at(6).kind, int(LogKind::Mode));
        QCOMPARE(lines.at(8).kind, int(LogKind::Kick));
        QCOMPARE(lines.at(8).sender, QStringLiteral("bobby"));
        QCOMPARE(lines.at(9).kind, int(LogKind::Topic));
        QCOMPARE(lines.at(10).kind, int(LogKind::Part));
        QCOMPARE(lines.at(11).kind, int(LogKind::Quit));
        QVERIFY(lines.last().self); // the nick taken during the session
        QCOMPARE(lines.last().time, at(2024, 8, 6, 17, 47, 15));
    }

    void frenchEvents()
    {
        const QList<Parsed> lines = parseAll(QStringLiteral("#chan"), {
            QStringLiteral("**** DÉBUT DU JOURNAL À Mon Feb  3 10:00:00 2025"),
            QStringLiteral("févr. 03 10:00:01 *\tVous parlez maintenant sur #chan"),
            QStringLiteral("févr. 03 10:00:02 *\tLe sujet de #chan est : bienvenue"),
            QStringLiteral("févr. 03 10:00:02 *\tSujet de #chan choisi par bob!~bob@host (Fri Feb 16 23:57:24 2024)"),
            QStringLiteral("févr. 03 10:00:03 *\twonderer (~w@example.org) vient de rentrer"),
            QStringLiteral("févr. 03 10:00:04 *\tbeantaxi a quitté (Ping timeout: 260 seconds)"),
            QStringLiteral("févr. 03 10:00:05 *\tJanC est maintenant connu sous le nom de Guest5306"),
            QStringLiteral("févr. 03 10:00:06 *\tvuipuh (~v@example.org) est parti (Leaving)"),
            QStringLiteral("févr. 03 10:00:07 *\tthun (~t@example.org) est parti"),
            QStringLiteral("févr. 03 10:00:08 *\ttagada a donné la parole à Jahman_ Eiffel [a]drien"),
            QStringLiteral("févr. 03 10:00:09 *\tChanServ a enlevé la parole à Eiffel"),
            QStringLiteral("févr. 03 10:00:10 *\tisabella a enlevé l'état d'opérateur de canal à isabella"),
            QStringLiteral("févr. 03 10:00:11 *\tisabella supprime l'état de bannissement de *!*@1.2.3.4"),
            QStringLiteral("févr. 03 10:00:12 *\tX a mis la limite du canal à 368"),
            QStringLiteral("févr. 03 10:00:13 *\tQ a enlevé la limite du nombre d'utilisateurs"),
            QStringLiteral("févr. 03 10:00:14 *\tlithium.libera.chat a mis le mode +C sur #chan"),
            QStringLiteral("févr. 03 10:00:15 *\tgreycat ne rend plus $a:cantelope muet"),
            QStringLiteral("févr. 03 10:00:16 *\tisabella a expulsé Robinette de #chan (that was funny :))"),
            QStringLiteral("févr. 03 10:00:17 *\tormaaj a modifié le sujet pour : nouveau sujet"),
            QStringLiteral("févr. 03 10:00:18 *\tRéception d'un CTCP VERSION de bob"),
            QStringLiteral("févr. 03 10:00:19 *\tCanal #chan URL : https://example.org"),
            QStringLiteral("févr. 03 10:00:20 *\tVotre pseudonyme est maintenant Guest11054"),
            QStringLiteral("févr. 03 10:00:21 *\tVous avez été expulsé de #chan par X ((tagada) No reason supplied)"),
            QStringLiteral("**** FIN DU JOURNAL À Mon Feb  3 10:01:00 2025"),
        });
        QCOMPARE(texts(lines), (QStringList{
            QStringLiteral("You have joined #chan"),
            QStringLiteral("wonderer (~w@example.org) has joined"),
            QStringLiteral("beantaxi has quit (Ping timeout: 260 seconds)"),
            QStringLiteral("JanC is now known as Guest5306"),
            QStringLiteral("vuipuh has left (Leaving)"),
            QStringLiteral("thun has left"),
            QStringLiteral("tagada sets mode +vvv Jahman_ Eiffel [a]drien"),
            QStringLiteral("ChanServ sets mode -v Eiffel"),
            QStringLiteral("isabella sets mode -o isabella"),
            QStringLiteral("isabella sets mode -b *!*@1.2.3.4"),
            QStringLiteral("X sets mode +l 368"),
            QStringLiteral("Q sets mode -l"),
            QStringLiteral("lithium.libera.chat sets mode +C"),
            QStringLiteral("greycat sets mode -q $a:cantelope"),
            QStringLiteral("Robinette was kicked by isabella (that was funny :))"),
            QStringLiteral("ormaaj changed the topic to: nouveau sujet"),
            QStringLiteral("You are now known as Guest11054"),
            QStringLiteral("You were kicked from #chan by X ((tagada) No reason supplied)"),
        }));
        QCOMPARE(lines.first().time, at(2025, 2, 3, 10, 0, 1));
    }

    // HexChat's own lines are not actions; an action needs someone of the conversation
    void actionsAndNoise()
    {
        const QList<Parsed> lines = parseAll(QStringLiteral("#chan"), {
            QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:46:58 2024"),
            QStringLiteral("Aug 06 18:00:00 *\t[jj] (~jj@1.2.3.4): realname"),
            QStringLiteral("Aug 06 18:00:01 *\t#chan :You're not a channel operator"),
            QStringLiteral("Aug 06 18:00:02 *\tLooking up irc.example.org"),
            QStringLiteral("Aug 06 18:00:03 *\talice slaps bob around a bit"),
            QStringLiteral("Aug 06 18:00:04 *\tstranger does something"),
            QStringLiteral("Aug 06 18:00:05 >NickServ<\tidentify secret"),
            QStringLiteral("Aug 06 18:00:06 ->bob<-\tprivate"),
            QStringLiteral("Aug 06 18:00:07 -NickServ-\tYour password is secret"),
            QStringLiteral("Aug 06 18:00:08 -bob-\ta private notice shown here"),
            QStringLiteral("Aug 06 18:00:09 -bob/#chan-\tchannel notice"),
            QStringLiteral("Aug 06 18:00:10 <[a]drien>\tidentify secret"),
            QStringLiteral("Aug 06 18:00:11 <[a]drien>\tmsg x@channels.undernet.org login me secret"),
            QStringLiteral("Aug 06 18:00:12 <alice>\thi"),
            QStringLiteral("<alice>\tno time stamp"),
            QStringLiteral("\x01\x02 garbage"),
            QStringLiteral("Aug 06 18:00:13 <bob>\t[a]drien_: ping, but not [a]drien__x"),
            QStringLiteral("Aug 06 18:00:14 <bob>\tnot [a]drienx nor x[a]drien"),
        });
        QCOMPARE(texts(lines), (QStringList{
            QStringLiteral("slaps bob around a bit"),
            QStringLiteral("channel notice"),
            QStringLiteral("hi"),
            QStringLiteral("no time stamp"),
            QStringLiteral("[a]drien_: ping, but not [a]drien__x"),
            QStringLiteral("not [a]drienx nor x[a]drien"),
        }));
        QCOMPARE(lines.at(0).kind, int(LogKind::Action));
        QCOMPARE(lines.at(1).kind, int(LogKind::Notice));
        QCOMPARE(lines.at(1).sender, QStringLiteral("bob"));
        QCOMPARE(lines.at(3).time, at(2024, 8, 6, 18, 0, 12));
        QVERIFY(lines.at(4).highlight);
        QVERIFY(!lines.at(5).highlight);
    }

    void privateConversation()
    {
        const QList<Parsed> lines = parseAll(QStringLiteral("bob"), {
            QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:46:58 2024"),
            QStringLiteral("Aug 06 18:00:00 <bob>\thello"),
            QStringLiteral("Aug 06 18:00:01 -bob-\ta notice from bob"),
            QStringLiteral("Aug 06 18:00:02 -carol-\ta notice from someone else"),
            QStringLiteral("Aug 06 18:00:03 *\tbob smiles"),
            QStringLiteral("Aug 06 18:00:04 *\tbob has quit (bye)"),
        });
        QCOMPARE(texts(lines), (QStringList{QStringLiteral("hello"), QStringLiteral("a notice from bob"),
                                            QStringLiteral("smiles"), QStringLiteral("bob has quit (bye)")}));
    }

    // The stamps have no year: it follows the months from the last header
    void yearChanges()
    {
        const QList<Parsed> lines = parseAll(QStringLiteral("#chan"), {
            QStringLiteral("**** BEGIN LOGGING AT Tue Dec 31 23:59:58 2024"),
            QStringLiteral("Dec 31 23:59:59 <bob>\tbye 2024"),
            QStringLiteral("Jan 01 00:00:01 <bob>\thello 2025"),
            QStringLiteral("févr. 28 12:00:00 <bob>\tlater"),
            QStringLiteral("**** BEGIN LOGGING AT Wed Jan  1 00:00:05 2025"),
            QStringLiteral("Dec 31 23:59:59 <bob>\tlate line of 2024"),
            QStringLiteral("**** BEGIN LOGGING AT Fri Feb 28 10:00:00 2025"),
            QStringLiteral("Feb 29 10:00:01 <bob>\tno such day"),
        });
        QCOMPARE(lines.size(), 4);
        QCOMPARE(lines.at(0).time, at(2024, 12, 31, 23, 59, 59));
        QCOMPARE(lines.at(1).time, at(2025, 1, 1, 0, 0, 1));
        QCOMPARE(lines.at(2).time, at(2025, 2, 28, 12, 0, 0));
        QCOMPARE(lines.at(3).time, at(2024, 12, 31, 23, 59, 59));
    }

    void import()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString hexchat = dir.filePath(QStringLiteral("HexChat"));
        write(hexchat + QStringLiteral("/servlist.conf"), {
            QStringLiteral("v=2.16.2"), QString(),
            QStringLiteral("N=Example"), QStringLiteral("I=[a]drien"), QStringLiteral("P=do-not-read"),
            QStringLiteral("S=eu.example.org/6697"), QString(),
            QStringLiteral("N=Other Net"), QStringLiteral("S=irc.other.net"),
        });
        write(hexchat + QStringLiteral("/hexchat.conf"), {QStringLiteral("irc_nick1 = [a]drien"),
                                                          QStringLiteral("irc_nick2 = [a]drien_")});
        const QString chan = hexchat + QStringLiteral("/logs/Example/#chan.log");
        write(chan, {
            QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:00:00 2024"),
            QStringLiteral("Aug 06 17:00:01 <alice>\told words"),
            QStringLiteral("Aug 06 17:00:02 <bob>\tmore old words"),
            QStringLiteral("Aug 06 19:00:00 <alice>\tsaid while adIRC ran too"),
        });
        const QString query = hexchat + QStringLiteral("/logs/Example/bob.log");
        write(query, {
            QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:00:00 2024"),
            QStringLiteral("Aug 06 17:30:00 <bob>\tprivate words"),
        });
        for (const char *name : {"server.log", "Example.log", ".log", "NickServ.log", "Example.Chat.log"})
            write(hexchat + QStringLiteral("/logs/Example/") + QLatin1String(name),
                  {QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:00:00 2024"),
                   QStringLiteral("Aug 06 17:00:01 <NickServ>\tsecret words")});
        write(hexchat + QStringLiteral("/logs/Other Net/#elsewhere.log"),
              {QStringLiteral("**** BEGIN LOGGING AT Tue Aug  6 17:00:00 2024"),
               QStringLiteral("Aug 06 16:00:01 <carol>\tfar words")});

        LogStore store;
        QVERIFY(store.open(dir.filePath(QStringLiteral("logs.sqlite"))));
        // adIRC logged #chan itself from 18:00
        LogEntry live;
        live.network = QStringLiteral("irc.example.org");
        live.buffer = QStringLiteral("#chan");
        live.time = at(2024, 8, 6, 18, 0, 0);
        live.sender = QStringLiteral("alice");
        live.text = QStringLiteral("live words");
        QVERIFY(store.append({live}));

        HexChatImportOptions options;
        options.folder = hexchat;
        options.networkKeys.insert(QStringLiteral("irc.example.org"), QStringLiteral("irc.example.org"));
        HexChatImportResult r = HexChatImport::run(store, options);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.files, 3);
        QCOMPARE(r.imported, qint64(4));
        QCOMPARE(r.overlapping, qint64(1));
        QCOMPARE(r.networks, (QStringList{QStringLiteral("Example -> irc.example.org"),
                                          QStringLiteral("Other Net -> irc.other.net")}));
        QCOMPARE(store.count(LogOrigin::HexChat), qint64(4));

        // In time order with adIRC's own lines
        QStringList chanTexts;
        for (const LogEntry &e : store.recent(QStringLiteral("irc.example.org"), QStringLiteral("#chan"), 10))
            chanTexts << e.text;
        QCOMPARE(chanTexts, (QStringList{QStringLiteral("old words"), QStringLiteral("more old words"),
                                         QStringLiteral("live words")}));
        LogSearchQuery words;
        words.text = QStringLiteral("words");
        QStringList found;
        for (const LogHit &h : store.search(words))
            found << h.entry.text;
        QCOMPARE(found, (QStringList{QStringLiteral("live words"), QStringLiteral("private words"),
                                     QStringLiteral("more old words"), QStringLiteral("old words"),
                                     QStringLiteral("far words")}));
        QCOMPARE(store.recent(QStringLiteral("irc.example.org"), QStringLiteral("bob"), 10).size(), 1);
        QCOMPARE(store.recent(QStringLiteral("irc.other.net"), QStringLiteral("#elsewhere"), 10).size(), 1);

        // Again: nothing new
        r = HexChatImport::run(store, options);
        QVERIFY(r.ok);
        QCOMPARE(r.imported, qint64(0));
        QCOMPARE(store.count(LogOrigin::HexChat), qint64(4));

        // HexChat wrote more: only that is imported
        write(query, {QStringLiteral("Aug 06 17:31:00 <bob>\tnew private words")}, true);
        r = HexChatImport::run(store, options);
        QVERIFY(r.ok);
        QCOMPARE(r.imported, qint64(1));
        QCOMPARE(r.alreadyImported, qint64(1));
        QCOMPARE(store.count(LogOrigin::HexChat), qint64(5));

        // Taken back out
        QCOMPARE(store.removeOrigin(LogOrigin::HexChat, HexChatImport::metaPrefix()), qint64(5));
        found.clear();
        for (const LogHit &h : store.search(words))
            found << h.entry.text;
        QCOMPARE(found, QStringList{QStringLiteral("live words")});
        r = HexChatImport::run(store, options);
        QCOMPARE(r.imported, qint64(5));
    }

    void missingFolder()
    {
        QTemporaryDir dir;
        LogStore store;
        QVERIFY(store.open(dir.filePath(QStringLiteral("logs.sqlite"))));
        HexChatImportOptions options;
        options.folder = dir.filePath(QStringLiteral("nowhere"));
        const HexChatImportResult r = HexChatImport::run(store, options);
        QVERIFY(!r.ok);
        QVERIFY(!r.error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestHexChatLog)
#include "tst_hexchatlog.moc"
