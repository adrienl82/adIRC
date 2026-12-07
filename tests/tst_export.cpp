// SPDX-License-Identifier: GPL-3.0-or-later
#include "conversationexport.h"
#include "logexport.h"
#include "messagelog.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

namespace {

// Sunday, March 1, 2026 and the day after
const QDate kSunday(2026, 3, 1);
const QDate kMonday(2026, 3, 2);

LogEntry line(const QDate &day, const QString &time, int kind, const QString &sender, const QString &text,
              bool highlight = false)
{
    LogEntry e;
    e.network = u"test"_s;
    e.buffer = u"#chan"_s;
    e.time = QDateTime(day, QTime::fromString(time, u"HH:mm"_s));
    e.kind = kind;
    e.sender = sender;
    e.text = text;
    e.highlight = highlight;
    return e;
}

// A conversation of two days with every kind of line
QList<LogEntry> conversation()
{
    return {
        line(kSunday, u"09:05"_s, LogKind::Message, u"alice"_s, u"hello \x02world\x02"_s),
        line(kSunday, u"09:06"_s, LogKind::Action, u"alice"_s, u"waves"_s),
        line(kSunday, u"09:07"_s, LogKind::Notice, u"bob"_s, u"a notice"_s),
        line(kSunday, u"09:08"_s, LogKind::Join, u"carol"_s, u"carol (c@host) has joined"_s),
        line(kMonday, u"10:00"_s, LogKind::Part, u"carol"_s, u"carol has left"_s),
        line(kMonday, u"10:01"_s, LogKind::Nick, u"dave"_s, u"dave is now known as erin"_s),
        line(kMonday, u"10:02"_s, LogKind::Kick, u"alice"_s, u"erin was kicked by alice"_s),
        line(kMonday, u"10:03"_s, LogKind::Topic, u"alice"_s, u"alice changed the topic"_s),
        line(kMonday, u"10:04"_s, LogKind::Message, u"alice"_s, u"line one\nline two"_s),
    };
}

LogExport::Options options(LogExport::Format format)
{
    LogExport::Options o;
    o.format = format;
    o.locale = QLocale(QLocale::English, QLocale::UnitedStates);
    o.conversation = u"#chan"_s;
    o.network = u"Example"_s;
    o.footer = u"Exported by adIRC"_s;
    return o;
}

// The file the lines make, and how many were written
QString written(const LogExport::Options &o, const QList<LogEntry> &entries, qint64 *lines = nullptr)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    LogExport::Writer writer(&buffer, o);
    writer.begin(entries.isEmpty() ? QDateTime() : entries.first().time,
                 entries.isEmpty() ? QDateTime() : entries.last().time);
    for (const LogEntry &e : entries)
        writer.add(e);
    if (!writer.end())
        return u"(failed)"_s;
    if (lines)
        *lines = writer.lines();
    return QString::fromUtf8(buffer.data());
}

QString readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

} // namespace

// The conversations written to files: the text and the page the lines make
// (LogExport), and the choices of the dialog over a log (ConversationExport)
class TestExport : public QObject
{
    Q_OBJECT

private slots:
    void dates()
    {
        const QLocale us(QLocale::English, QLocale::UnitedStates);
        const QLocale fr(QLocale::French, QLocale::France);
        const QLocale de(QLocale::German, QLocale::Germany);
        // The long format without its weekday
        QCOMPARE(LogExport::date(kSunday, us), u"March 1, 2026"_s);
        QCOMPARE(LogExport::date(kSunday, fr), u"1 mars 2026"_s);
        QCOMPARE(LogExport::date(kSunday, de), u"1. März 2026"_s);

        QVERIFY(LogExport::isArrival(LogKind::Join));
        QVERIFY(LogExport::isArrival(LogKind::Part));
        QVERIFY(LogExport::isArrival(LogKind::Quit));
        QVERIFY(LogExport::isArrival(LogKind::Nick));
        QVERIFY(LogExport::isArrival(LogKind::Netsplit));
        QVERIFY(LogExport::isArrival(LogKind::Netjoin));
        QVERIFY(!LogExport::isArrival(LogKind::Kick));
        QVERIFY(!LogExport::isArrival(LogKind::Topic));
        QVERIFY(!LogExport::isArrival(LogKind::Message));
    }

    void text()
    {
        qint64 lines = 0;
        const QString out = written(options(LogExport::Text), conversation(), &lines);
        QCOMPARE(lines, qint64(9));
        QCOMPARE(out, u"#chan · Example\n"
                      "From March 1, 2026 to March 2, 2026\n"
                      "\n"
                      "--- Sunday, March 1, 2026 ---\n"
                      "[09:05] <alice> hello world\n"
                      "[09:06] * alice waves\n"
                      "[09:07] -bob- a notice\n"
                      "[09:08] --> carol (c@host) has joined\n"
                      "\n"
                      "--- Monday, March 2, 2026 ---\n"
                      "[10:00] <-- carol has left\n"
                      "[10:01] --- dave is now known as erin\n"
                      "[10:02] <-- erin was kicked by alice\n"
                      "[10:03] --- alice changed the topic\n"
                      "[10:04] <alice> line one\n"
                      "                line two\n"
                      "\n"
                      "Exported by adIRC\n"_s);

        // In French, with seconds, on one day, without the arrivals
        LogExport::Options o = options(LogExport::Text);
        o.locale = QLocale(QLocale::French, QLocale::France);
        o.timeFormat = u"HH:mm:ss"_s;
        o.onDay = u"Le %1"_s;
        o.arrivals = false;
        o.footer.clear();
        const QList<LogEntry> sunday = conversation().mid(0, 4);
        QCOMPARE(written(o, sunday, &lines), u"#chan · Example\n"
                                              "Le 1 mars 2026\n"
                                              "\n"
                                              "--- Dimanche 1 mars 2026 ---\n"
                                              "[09:05:00] <alice> hello world\n"
                                              "[09:06:00] * alice waves\n"
                                              "[09:07:00] -bob- a notice\n"_s);
        QCOMPARE(lines, qint64(3));

        // Nothing: the top alone
        o.network.clear();
        QCOMPARE(written(o, {}), u"#chan\n"_s);
    }

    void arrivalsLeftOut()
    {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        LogExport::Options o = options(LogExport::Text);
        o.arrivals = false;
        LogExport::Writer writer(&buffer, o);
        const QList<LogEntry> all = conversation();
        int added = 0;
        for (const LogEntry &e : all)
            added += writer.add(e) ? 1 : 0;
        QVERIFY(writer.end());
        // Join, Part and Nick left out; the kick and the topic kept
        QCOMPARE(added, 6);
        QCOMPARE(writer.lines(), qint64(6));
        const QString out = QString::fromUtf8(buffer.data());
        QVERIFY(!out.contains(u"has joined"_s));
        QVERIFY(!out.contains(u"has left"_s));
        QVERIFY(!out.contains(u"known as"_s));
        QVERIFY(out.contains(u"[10:02] <-- erin was kicked by alice"_s));
        QVERIFY(out.contains(u"[10:03] --- alice changed the topic"_s));
    }

    // Messages deleted: said so, by whom when not by their author; an action
    // as a message; their text, were it still there, never written
    void deleted()
    {
        LogEntry own = line(kSunday, u"09:05"_s, LogKind::Message, u"alice"_s, u"a secret"_s);
        own.redacted = true;
        own.redactedBy = u"Alice"_s;
        LogEntry byOp = line(kSunday, u"09:06"_s, LogKind::Action, u"bob"_s, QString());
        byOp.redacted = true;
        byOp.redactedBy = u"carol <op>"_s;
        LogEntry unknown = line(kSunday, u"09:07"_s, LogKind::Notice, u"dave"_s, QString());
        unknown.redacted = true;
        const QList<LogEntry> entries = {own, byOp, unknown,
                                         line(kSunday, u"09:08"_s, LogKind::Message, u"erin"_s, u"still here"_s)};
        LogExport::Options o = options(LogExport::Text);
        o.footer.clear();
        o.deletedBy = u"Deleted by %1"_s;
        QCOMPARE(written(o, entries), u"#chan · Example\n"
                                      "On March 1, 2026\n"
                                      "\n"
                                      "--- Sunday, March 1, 2026 ---\n"
                                      "[09:05] <alice> Message deleted\n"
                                      "[09:06] <bob> Deleted by carol <op>\n"
                                      "[09:07] -dave- Message deleted\n"
                                      "[09:08] <erin> still here\n"_s);

        o.format = LogExport::Html;
        const QString page = written(o, entries);
        QVERIFY(!page.contains(u"a secret"_s));
        QVERIFY(page.contains(u">alice</td><td class=\"m\"><em>Message deleted</em></td></tr>\n"_s));
        QVERIFY(page.contains(u">bob</td><td class=\"m\"><em>Deleted by carol &lt;op&gt;</em></td></tr>\n"_s));
        QVERIFY(!page.contains(u"class=\"act\""_s));
        QVERIFY(page.contains(u">-dave-</td><td class=\"m\"><em>Message deleted</em></td></tr>\n"_s));
    }

    void html()
    {
        LogExport::Options o = options(LogExport::Html);
        o.conversation = u"<#chan>"_s;
        o.network = u"Ex & co"_s;
        o.footer = u"Exported by adIRC <today>"_s;
        QList<LogEntry> entries = conversation();
        entries << line(kMonday, u"10:05"_s, LogKind::Message, u"bob"_s,
                        u"<b>not bold</b> & https://example.org/?a=1&b=2 \x03" "04red\x03"_s, true);
        qint64 lines = 0;
        const QString out = written(o, entries, &lines);
        QCOMPARE(lines, qint64(10));

        QVERIFY(out.startsWith(u"<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"_s));
        QVERIFY(out.endsWith(u"</table>\n<footer>Exported by adIRC &lt;today&gt;</footer>\n</main>\n</body>\n</html>\n"_s));
        // The names written as text
        QVERIFY(out.contains(u"<title>&lt;#chan&gt; · Ex &amp; co</title>"_s));
        QVERIFY(out.contains(u"<h1>&lt;#chan&gt;</h1>"_s));
        QVERIFY(out.contains(u"<p class=\"sub\">Ex &amp; co · From March 1, 2026 to March 2, 2026</p>"_s));
        // A line for each day
        QVERIFY(out.contains(u"<tr class=\"day\"><td colspan=\"3\">Sunday, March 1, 2026</td></tr>\n"_s));
        QVERIFY(out.contains(u"<tr class=\"day\"><td colspan=\"3\">Monday, March 2, 2026</td></tr>\n"_s));
        QCOMPARE(out.count(u"<tr class=\"day\">"_s), 2);
        QCOMPARE(out.count(u"<tr"_s), 12);

        // The nick in its color, the same each time
        const QRegularExpression aliceColor(u"<td class=\"n\" style=\"color:(#[0-9a-f]{6})\">alice</td>"_s);
        const QRegularExpressionMatch alice = aliceColor.match(out);
        QVERIFY(alice.hasMatch());
        QVERIFY(out.contains(u"<tr><td class=\"t\">09:05</td><td class=\"n\" style=\"color:%1\">alice</td>"
                             "<td class=\"m\">hello <span style=\"font-weight:600\">world</span></td></tr>\n"_s
                                 .arg(alice.captured(1))));
        QVERIFY(out.contains(u"<tr class=\"act\"><td class=\"t\">09:06</td><td class=\"n\" style=\"color:%1\">•</td>"
                             "<td class=\"m\"><span class=\"who\" style=\"color:%1\">alice</span> waves</td></tr>\n"_s
                                 .arg(alice.captured(1))));
        QVERIFY(out.contains(u"<tr class=\"notice\"><td class=\"t\">09:07</td>"_s));
        QVERIFY(out.contains(u">-bob-</td><td class=\"m\">a notice</td>"_s));
        // Arrivals in green, departures in red, the other events plain
        QVERIFY(out.contains(u"<tr class=\"ev\"><td class=\"t\">09:08</td><td class=\"n in\">→</td>"
                             "<td class=\"m\">carol (c@host) has joined</td></tr>\n"_s));
        QVERIFY(out.contains(u"<tr class=\"ev\"><td class=\"t\">10:00</td><td class=\"n out\">←</td>"_s));
        QVERIFY(out.contains(u"<tr class=\"ev\"><td class=\"t\">10:02</td><td class=\"n out\">←</td>"_s));
        QVERIFY(out.contains(u"<tr class=\"ev\"><td class=\"t\">10:01</td><td class=\"n\">•</td>"_s));
        // The lines of a message under one another
        QVERIFY(out.contains(u"<td class=\"m\">line one<br>line two</td>"_s));
        // What was said escaped, its links and colors kept; a mention marked
        QVERIFY(out.contains(u"<tr class=\"hl\"><td class=\"t\">10:05</td>"_s));
        QVERIFY(out.contains(u"&lt;b&gt;not bold&lt;/b&gt; &amp; "_s));
        QVERIFY(out.contains(u"<a href=\"https://example.org/?a=1&amp;b=2\"><span style=\"color:#0969da\">"_s));
        QVERIFY(out.contains(u">red</span>"_s));
        QVERIFY(!out.contains(u"<b>"_s));
        QVERIFY(!out.contains(QChar(0x03)));

        // In French
        o.locale = QLocale(QLocale::French, QLocale::France);
        QVERIFY(written(o, entries).contains(u"<html lang=\"fr\">"_s));
    }

    void writeFailed()
    {
        QBuffer buffer;
        buffer.open(QIODevice::ReadOnly);
        LogExport::Writer writer(&buffer, options(LogExport::Text));
        writer.begin({}, {});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"ReadOnly device"_s));
        QVERIFY(!writer.end());
    }

    // The dialog's choices over a log: the conversations, the days, the
    // lines they make, the file proposed and written
    void conversationExport()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Closed before the folder is removed
        std::unique_ptr<MessageLog> log(new MessageLog(dir.filePath(u"logs.sqlite"_s)));
        QTRY_VERIFY(log->isReady());

        const QDate today = QDate::currentDate();
        const auto at = [](const QDate &day, int minute, const QString &buffer, int kind, const QString &text,
                           const QString &network = u"test"_s) {
            LogEntry e;
            e.network = network;
            e.buffer = buffer;
            e.time = day.startOfDay().addSecs(60 * (minute + 1));
            e.kind = kind;
            e.sender = u"alice"_s;
            e.text = text;
            return e;
        };
        // #adirc: 40 days ago, 10 days ago, 2 days ago and today
        log->append(at(today.addDays(-40), 0, u"#adirc"_s, LogKind::Message, u"long ago"_s));
        log->append(at(today.addDays(-10), 0, u"#adirc"_s, LogKind::Join, u"alice has joined"_s));
        log->append(at(today.addDays(-10), 1, u"#adirc"_s, LogKind::Message, u"ten days ago"_s));
        log->append(at(today.addDays(-2), 0, u"#adirc"_s, LogKind::Message, u"two days ago"_s));
        log->append(at(today, 0, u"#adirc"_s, LogKind::Join, u"alice has joined"_s));
        log->append(at(today, 1, u"#adirc"_s, LogKind::Message, u"<today> & now"_s));
        log->append(at(today, 2, u"#ADIRC"_s, LogKind::Action, u"waves"_s));
        // The console is not a conversation; another network
        log->append(at(today, 0, u"*"_s, LogKind::Notice, u"server notice"_s));
        log->append(at(today, 0, u"Bob"_s, LogKind::Message, u"hi"_s, u"other"_s));

        const QString settingsFile = dir.filePath(u"adIRC.ini"_s);
        std::unique_ptr<ConversationExport> exporter(new ConversationExport(log.get(), settingsFile));
        exporter->setNetworkNamer([](const QString &key) { return key == u"test"_s ? u"Test network"_s : QString(); });
        QVERIFY(exporter->isAvailable());
        QCOMPARE(exporter->current(), -1);

        exporter->load(u"test"_s, u"#adirc"_s);
        QVERIFY(exporter->isLoading());
        QTRY_VERIFY(!exporter->isLoading());
        // By the name of the network, the console left out
        const QVariantList conversations = exporter->conversations();
        QCOMPARE(conversations.size(), 2);
        QCOMPARE(conversations.at(0).toMap().value(u"label"_s).toString(), u"Bob · other"_s);
        const QVariantMap adirc = conversations.at(1).toMap();
        QCOMPARE(adirc.value(u"label"_s).toString(), u"#ADIRC · Test network"_s);
        QCOMPARE(adirc.value(u"buffer"_s).toString(), u"#ADIRC"_s); // as last written
        QCOMPARE(adirc.value(u"network"_s).toString(), u"test"_s);
        QCOMPARE(adirc.value(u"networkName"_s).toString(), u"Test network"_s);
        QCOMPARE(adirc.value(u"lines"_s).toLongLong(), qint64(7));
        QCOMPARE(exporter->current(), 1);

        // Everything, then fewer days
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(7));
        QCOMPARE(exporter->first().date(), today.addDays(-40));
        QCOMPARE(exporter->last().date(), today);
        exporter->setPeriod(ConversationExport::Today);
        QVERIFY(!exporter->isCounted());
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(3));
        exporter->setPeriod(ConversationExport::Week);
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(4));
        exporter->setPeriod(ConversationExport::Month);
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(6));

        // Chosen days: from the first logged to today at first
        exporter->setPeriod(ConversationExport::Dates);
        QCOMPARE(exporter->from(), today.addDays(-40).toString(Qt::ISODate));
        QCOMPARE(exporter->to(), today.toString(Qt::ISODate));
        QVERIFY(exporter->datesValid());
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(7));
        exporter->setFrom(u""_s);
        exporter->setTo(today.addDays(-10).toString(Qt::ISODate));
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(3)); // the last day whole
        exporter->setFrom(u"2026-13-01"_s);
        QVERIFY(!exporter->datesValid());
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(0));
        exporter->setFrom(today.toString(Qt::ISODate));
        QVERIFY(!exporter->datesValid()); // after the last
        exporter->setFrom(u" %1 "_s.arg(today.addDays(-2).toString(Qt::ISODate)));
        exporter->setTo(today.toString(Qt::ISODate));
        QVERIFY(exporter->datesValid());
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(4));

        // Without the arrivals
        exporter->setArrivals(false);
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(3));

        // The file proposed: named after the conversation and its days
        const QString days = today.addDays(-2).toString(Qt::ISODate) + u" - "_s + today.toString(Qt::ISODate);
        QCOMPARE(exporter->suggestedFile().fileName(), u"#ADIRC (Test network) %1.txt"_s.arg(days));
        exporter->setFormat(ConversationExport::Html);
        QCOMPARE(exporter->suggestedFile().fileName(), u"#ADIRC (Test network) %1.html"_s.arg(days));

        // Written
        QSignalSpy finished(exporter.get(), &ConversationExport::finished);
        const QString path = dir.filePath(u"out.html"_s);
        exporter->exportTo(QUrl::fromLocalFile(path), u"HH:mm"_s);
        QVERIFY(exporter->isBusy());
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(!exporter->isBusy());
        QCOMPARE(finished.at(0).at(0).toBool(), true);
        QCOMPARE(finished.at(0).at(1).toLongLong(), qint64(3));
        QCOMPARE(finished.at(0).at(2).toString(), QDir::toNativeSeparators(path));
        QVERIFY(finished.at(0).at(3).toString().isEmpty());
        const QString page = readFile(path);
        QVERIFY(page.startsWith(u"<!DOCTYPE html>"_s));
        QVERIFY(page.contains(u"<h1>#ADIRC</h1>"_s));
        QVERIFY(page.contains(u"<p class=\"sub\">Test network · From "_s));
        QVERIFY(page.contains(u"two days ago"_s));
        QVERIFY(page.contains(u"&lt;today&gt; &amp; now"_s));
        QVERIFY(page.contains(u"<span class=\"who\""_s));
        QVERIFY(!page.contains(u"has joined"_s));
        QVERIFY(!page.contains(u"ten days ago"_s));
        QVERIFY(page.contains(u"<footer>Exported by adIRC on "_s));
        // The folder kept for the next time
        QCOMPARE(QDir(exporter->folder().toLocalFile()), QDir(dir.path()));
        QCOMPARE(QFileInfo(exporter->suggestedFile().toLocalFile()).absolutePath(), QFileInfo(path).absolutePath());

        // As text, everything
        exporter->setPeriod(ConversationExport::Everything);
        exporter->setArrivals(true);
        exporter->setFormat(ConversationExport::Text);
        QTRY_VERIFY(exporter->isCounted());
        const QString textPath = dir.filePath(u"out.txt"_s);
        exporter->exportTo(QUrl::fromLocalFile(textPath));
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.at(1).at(1).toLongLong(), qint64(7));
        const QStringList text = readFile(textPath).split(u'\n');
        QCOMPARE(text.at(0), u"#ADIRC · Test network"_s);
        QVERIFY(text.at(1).startsWith(u"From "_s));
        QVERIFY(text.contains(u"[00:01] <alice> long ago"_s));
        QVERIFY(text.contains(u"[00:03] * alice waves"_s));
        QVERIFY(text.contains(u"[00:01] --> alice has joined"_s));

        // A name without an extension: that of the format
        exporter->exportTo(QUrl::fromLocalFile(dir.filePath(u"no extension"_s)));
        QTRY_COMPARE(finished.size(), 3);
        QCOMPARE(finished.at(2).at(0).toBool(), true);
        QCOMPARE(finished.at(2).at(2).toString(), QDir::toNativeSeparators(dir.filePath(u"no extension.txt"_s)));
        QVERIFY(QFile::exists(dir.filePath(u"no extension.txt"_s)));
        QVERIFY(!QFile::exists(dir.filePath(u"no extension"_s)));
        finished.clear();

        // Not written: a folder that is not there (not proposed the next
        // time), a file of the web
        exporter->exportTo(QUrl::fromLocalFile(dir.filePath(u"missing/out.txt"_s)));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toBool(), false);
        QVERIFY(!finished.at(0).at(3).toString().isEmpty());
        QVERIFY(!QFile::exists(dir.filePath(u"missing/out.txt"_s)));
        QCOMPARE(QDir(exporter->folder().toLocalFile()), QDir(dir.path()));
        exporter->exportTo(QUrl(u"https://example.org/out.txt"_s));
        QCOMPARE(finished.size(), 2);
        QCOMPARE(finished.at(1).at(0).toBool(), false);
        QVERIFY(!finished.at(1).at(3).toString().isEmpty());

        // The choices kept: the format, the arrivals, the folder
        exporter->setArrivals(false);
        exporter->setFormat(ConversationExport::Html);
        const QSettings settings(settingsFile, QSettings::IniFormat);
        QCOMPARE(settings.value(u"export/format"_s).toString(), u"html"_s);
        QCOMPARE(settings.value(u"export/arrivals"_s).toBool(), false);
        ConversationExport again(log.get(), settingsFile);
        QCOMPARE(again.format(), ConversationExport::Html);
        QVERIFY(!again.arrivals());
        QCOMPARE(QDir(again.folder().toLocalFile()), QDir(dir.path()));

        // The one chosen before stays chosen when read again
        exporter->setCurrent(0);
        exporter->load();
        QTRY_VERIFY(!exporter->isLoading());
        QCOMPARE(exporter->current(), 0);
        // One that has no logs: none chosen
        exporter->load(u"test"_s, u"#nothing"_s);
        QTRY_VERIFY(!exporter->isLoading());
        QCOMPARE(exporter->current(), -1);
        QTRY_VERIFY(exporter->isCounted());
        QCOMPARE(exporter->lines(), qint64(0));
        QCOMPARE(exporter->suggestedFile().fileName(), u"adIRC.html"_s);

        // Without logs
        ConversationExport none(nullptr, settingsFile);
        QVERIFY(!none.isAvailable());
        none.load();
        QVERIFY(!none.isLoading());
    }

    void fileNames()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        std::unique_ptr<MessageLog> log(new MessageLog(dir.filePath(u"logs.sqlite"_s)));
        QTRY_VERIFY(log->isReady());
        LogEntry e;
        e.network = u"irc.example.org"_s;
        e.buffer = u"a<b>:c\"d/e\\f|g?h*i."_s;
        e.time = QDateTime(QDate(2026, 1, 5), QTime(12, 0));
        e.text = u"hi"_s;
        log->append(e);
        ConversationExport exporter(log.get(), dir.filePath(u"adIRC.ini"_s));
        exporter.load(e.network, e.buffer);
        QTRY_VERIFY(!exporter.isLoading());
        QCOMPARE(exporter.current(), 0);
        QTRY_VERIFY(exporter.isCounted());
        // What the systems refuse in a name replaced, the network's key
        // when it has no name
        QCOMPARE(exporter.suggestedFile().fileName(), u"a_b__c_d_e_f_g_h_i. (irc.example.org) 2026-01-05.txt"_s);
        QCOMPARE(exporter.dateText(e.time), u"January 5, 2026"_s);
        QVERIFY(exporter.dateText({}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestExport)
#include "tst_export.moc"
