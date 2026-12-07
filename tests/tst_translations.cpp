// SPDX-License-Identifier: GPL-3.0-or-later
// The translations of the interface (translations/adirc_<code>.ts): every
// text translated, with its placeholders, built into the resources, and up
// to date with the sources
#include "language.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>
#include <QXmlStreamReader>

namespace {

struct Message
{
    QString context;
    QString source;
    QString comment;
    QString translation;
    QString type; // "unfinished", "vanished", "obsolete", or empty when done
};

QList<Message> readTs(const QString &path, QString *error)
{
    QList<Message> messages;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return messages;
    }
    QXmlStreamReader xml(&file);
    QString context;
    while (!xml.atEnd()) {
        if (!xml.readNextStartElement())
            continue;
        if (xml.name() == QLatin1String("context")) {
            context.clear();
        } else if (xml.name() == QLatin1String("name")) {
            context = xml.readElementText();
        } else if (xml.name() == QLatin1String("message")) {
            Message m;
            m.context = context;
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("source")) {
                    m.source = xml.readElementText();
                } else if (xml.name() == QLatin1String("comment")) {
                    m.comment = xml.readElementText();
                } else if (xml.name() == QLatin1String("translation")) {
                    m.type = xml.attributes().value(QLatin1String("type")).toString();
                    m.translation = xml.readElementText();
                } else {
                    xml.skipCurrentElement();
                }
            }
            messages << m;
        }
    }
    if (xml.hasError())
        *error = xml.errorString();
    return messages;
}

QStringList tsFiles()
{
    const QDir dir(QStringLiteral(ADIRC_SOURCE_DIR "/translations"));
    QStringList files;
    for (const QString &name : dir.entryList({QStringLiteral("adirc_*.ts")}, QDir::Files, QDir::Name))
        files << dir.filePath(name);
    return files;
}

QString describe(const Message &m)
{
    return QStringLiteral("[%1] %2%3").arg(m.context, m.source, m.comment.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m.comment));
}

// What has to stay as it is: the placeholders, the HTML tags
QStringList kept(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(R"(%L?\d+|%n|</?(?:a|b|i|u|s|br|p|span|font|code|tt|small|big)\b[^>]*>)"));
    QStringList out;
    for (const QRegularExpressionMatch &match : re.globalMatch(text))
        out << match.captured();
    out.sort();
    return out;
}

} // namespace

class TestTranslations : public QObject
{
    Q_OBJECT

private slots:
    void complete_data();
    void complete();
    void builtIn();
    void upToDate();
    void language();
};

void TestTranslations::complete_data()
{
    QTest::addColumn<QString>("path");
    for (const QString &path : tsFiles())
        QTest::newRow(qPrintable(QFileInfo(path).fileName())) << path;
}

// Every text translated, with the same placeholders and tags, and the
// spaces at the ends that put it after another one
void TestTranslations::complete()
{
    QFETCH(QString, path);
    QString error;
    const QList<Message> messages = readTs(path, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(messages.size() > 500);

    QStringList problems;
    for (const Message &m : messages) {
        if (!m.type.isEmpty() || m.translation.isEmpty()) {
            problems << QStringLiteral("not translated (%1): %2").arg(m.type, describe(m));
            continue;
        }
        if (kept(m.source) != kept(m.translation))
            problems << QStringLiteral("placeholders or tags differ: %1 -> %2").arg(describe(m), m.translation);
        const auto edges = [](const QString &s) {
            return QStringLiteral("%1|%2").arg(s.startsWith(u' ')).arg(s.endsWith(u' '));
        };
        if (edges(m.source) != edges(m.translation))
            problems << QStringLiteral("spaces at the ends differ: %1 -> \"%2\"").arg(describe(m), m.translation);
        if (m.source.endsWith(u'…') != m.translation.endsWith(u'…'))
            problems << QStringLiteral("ellipsis differs: %1 -> %2").arg(describe(m), m.translation);
    }
    QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
}

// What the application loads (:/i18n) gives the translations of the files
void TestTranslations::builtIn()
{
    for (const QString &path : tsFiles()) {
        const QString code = QFileInfo(path).completeBaseName().mid(6);
        QVERIFY2(Language::available().contains(code), qPrintable(code));
        QCOMPARE(Language::apply(code), code);
        QString error;
        int checked = 0;
        for (const Message &m : readTs(path, &error)) {
            if (!m.type.isEmpty())
                continue;
            const QString text = QCoreApplication::translate(m.context.toUtf8().constData(), m.source.toUtf8().constData(),
                                                             m.comment.isEmpty() ? nullptr : m.comment.toUtf8().constData());
            QVERIFY2(text == m.translation, qPrintable(describe(m)));
            ++checked;
        }
        QVERIFY(checked > 500);
    }
    Language::apply(QStringLiteral("en"));
}

// The files have every text of the sources, and nothing else: run lupdate as
// the README says when a text changes
void TestTranslations::upToDate()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fresh = dir.filePath(QStringLiteral("fresh.ts"));
    QProcess lupdate;
    lupdate.setProcessChannelMode(QProcess::MergedChannels);
    lupdate.start(QStringLiteral(ADIRC_LUPDATE),
                  {QStringLiteral(ADIRC_SOURCE_DIR "/src"), QStringLiteral(ADIRC_SOURCE_DIR "/qml"), QStringLiteral("-ts"),
                   fresh, QStringLiteral("-locations"), QStringLiteral("none"), QStringLiteral("-no-obsolete")});
    if (!lupdate.waitForStarted(30000))
        QSKIP("lupdate cannot be started");
    QVERIFY(lupdate.waitForFinished(180000));
    QVERIFY2(lupdate.exitCode() == 0, lupdate.readAll().constData());

    QString error;
    QSet<QString> sources;
    for (const Message &m : readTs(fresh, &error))
        sources.insert(describe(m));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(sources.size() > 500);

    for (const QString &path : tsFiles()) {
        QSet<QString> translated;
        for (const Message &m : readTs(path, &error))
            translated.insert(describe(m));
        QStringList missing = (sources - translated).values();
        QStringList gone = (translated - sources).values();
        missing.sort();
        gone.sort();
        QVERIFY2(missing.isEmpty() && gone.isEmpty(),
                 qPrintable(QStringLiteral("%1 is not up to date.\nNot in it:\n%2\nNo longer in the sources:\n%3")
                                .arg(QFileInfo(path).fileName(), missing.join(u'\n'), gone.join(u'\n'))));
    }
}

void TestTranslations::language()
{
    QCOMPARE(Language::available().value(0), QStringLiteral("en"));
    QVERIFY(Language::available().contains(QStringLiteral("fr")));
    QCOMPARE(Language::nativeName(QStringLiteral("en")), QStringLiteral("English"));
    QCOMPARE(Language::nativeName(QStringLiteral("fr")), QStringLiteral("Français"));

    // A language adIRC speaks is itself; anything else is the system's
    QCOMPARE(Language::resolve(QStringLiteral("fr")), QStringLiteral("fr"));
    QCOMPARE(Language::resolve(QStringLiteral("en")), QStringLiteral("en"));
    QVERIFY(Language::available().contains(Language::systemLanguage()));
    QCOMPARE(Language::resolve(QStringLiteral("system")), Language::systemLanguage());
    QCOMPARE(Language::resolve(QStringLiteral("xx")), Language::systemLanguage());

    // Applied, and replaced
    QCOMPARE(Language::apply(QStringLiteral("fr")), QStringLiteral("fr"));
    QCOMPARE(Language::current(), QStringLiteral("fr"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quitter"));
    QCOMPARE(QCoreApplication::translate("InputBar", "Message %1", "channel"), QStringLiteral("Écrire sur %1"));
    QCOMPARE(QCoreApplication::translate("InputBar", "Message %1", "person"), QStringLiteral("Écrire à %1"));
    QCOMPARE(Language::apply(QStringLiteral("en")), QStringLiteral("en"));
    QCOMPARE(Language::current(), QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quit"));
    // Twice the same: still one set of translators
    Language::apply(QStringLiteral("fr"));
    Language::apply(QStringLiteral("fr"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quitter"));
    Language::apply(QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quit"));

    // Translations another object installed (QQmlApplicationEngine, Qt's in
    // the system's language) stay through apply(), until taken away
    QObject engine;
    auto *other = new QTranslator(&engine);
    QVERIFY(other->load(QStringLiteral("adirc_fr"), QStringLiteral(":/i18n")));
    QVERIFY(QCoreApplication::installTranslator(other));
    Language::apply(QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quitter"));
    Language::removeTranslationsOf(&engine);
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quit"));
    // The language chosen still applies after
    Language::apply(QStringLiteral("fr"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quitter"));
    Language::apply(QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("Main", "Quit"), QStringLiteral("Quit"));
}

QTEST_GUILESS_MAIN(TestTranslations)
#include "tst_translations.moc"
