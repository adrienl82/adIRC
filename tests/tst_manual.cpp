// SPDX-License-Identifier: GPL-3.0-or-later
// The manual (docs/manual): where adIRC finds it once installed, the page it
// opens, and the pages themselves: the same in each language, every link,
// picture and anchor where it points
#include "manual.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

namespace {

void writeFile(const QString &path, const QByteArray &data = "<!doctype html>")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

QString readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

const QString manualDir = QStringLiteral(ADIRC_SOURCE_DIR "/docs/manual");

QStringList pages(const QString &language)
{
    return QDir(manualDir + u'/' + language).entryList({QStringLiteral("*.html")}, QDir::Files, QDir::Name);
}

QSet<QString> ids(const QString &html)
{
    static const QRegularExpression re(QStringLiteral("\\bid=\"([^\"]+)\""));
    QSet<QString> out;
    for (const QRegularExpressionMatch &match : re.globalMatch(html))
        out.insert(match.captured(1));
    return out;
}

} // namespace

class TestManual : public QObject
{
    Q_OBJECT

private slots:
    void found_data();
    void found();
    void page();
    void sameInEachLanguage();
    void links();
};

void TestManual::found_data()
{
    QTest::addColumn<QString>("executable");
    QTest::addColumn<QString>("manual");
    QTest::newRow("windows") << "adIRC/bin" << "adIRC/docs/manual";
    QTest::newRow("macos") << "adIRC.app/Contents/MacOS" << "adIRC.app/Contents/Resources/docs/manual";
    QTest::newRow("linux") << "usr/bin" << "usr/share/doc/adirc/manual";
    QTest::newRow("beside") << "adIRC" << "adIRC/docs/manual";
}

// The manual of each package, found from the folder of the executable
void TestManual::found()
{
    QFETCH(QString, executable);
    QFETCH(QString, manual);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString appDir = dir.filePath(executable);
    QVERIFY(QDir().mkpath(appDir));
    QVERIFY(Manual::folder(appDir).isEmpty());

    // A folder without the manual's home page is not the manual
    QVERIFY(QDir().mkpath(dir.filePath(manual + QStringLiteral("/en"))));
    QVERIFY(Manual::folder(appDir).isEmpty());

    writeFile(dir.filePath(manual + QStringLiteral("/en/index.html")));
    QCOMPARE(Manual::folder(appDir), QDir::cleanPath(dir.filePath(manual)));
    QVERIFY(Manual::candidates(appDir).contains(QDir::cleanPath(dir.filePath(manual))));
}

// The home page in the language of the interface, else in English
void TestManual::page()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = dir.path();
    writeFile(folder + QStringLiteral("/en/index.html"));
    writeFile(folder + QStringLiteral("/fr/index.html"));
    QCOMPARE(Manual::page(folder, QStringLiteral("fr")), QUrl::fromLocalFile(folder + QStringLiteral("/fr/index.html")));
    QCOMPARE(Manual::page(folder, QStringLiteral("en")), QUrl::fromLocalFile(folder + QStringLiteral("/en/index.html")));
    QCOMPARE(Manual::page(folder, QStringLiteral("de")), QUrl::fromLocalFile(folder + QStringLiteral("/en/index.html")));
    QVERIFY(Manual::page(QString(), QStringLiteral("fr")).isEmpty());
}

// Each page in English and in French, with the same sections (anchors), so
// that the switch between the languages lands at the same place
void TestManual::sameInEachLanguage()
{
    const QStringList english = pages(QStringLiteral("en"));
    QVERIFY(english.contains(QStringLiteral("index.html")));
    QCOMPARE(pages(QStringLiteral("fr")), english);
    for (const QString &name : english) {
        const QSet<QString> en = ids(readFile(manualDir + QStringLiteral("/en/") + name));
        const QSet<QString> fr = ids(readFile(manualDir + QStringLiteral("/fr/") + name));
        if (en != fr)
            QFAIL(qPrintable(QStringLiteral("%1: anchors only in English: %2; only in French: %3")
                                 .arg(name, QStringList((en - fr).values()).join(u' '), QStringList((fr - en).values()).join(u' '))));
    }
}

// Every link and picture of the pages to a file of the manual that exists,
// and to an anchor of that page
void TestManual::links()
{
    static const QRegularExpression re(QStringLiteral("\\b(?:href|src)=\"([^\"]+)\""));
    QStringList broken;
    int count = 0;
    for (const QString &language : {QStringLiteral("en"), QStringLiteral("fr")}) {
        for (const QString &name : pages(language)) {
            const QString path = manualDir + u'/' + language + u'/' + name;
            const QString html = readFile(path);
            for (const QRegularExpressionMatch &match : re.globalMatch(html)) {
                const QString link = match.captured(1);
                if (link.contains(QLatin1String("://")) || link.startsWith(QLatin1String("mailto:")))
                    continue;
                ++count;
                const QString file = link.section(u'#', 0, 0).section(u'?', 0, 0);
                const QString anchor = link.section(u'#', 1);
                const QString target = file.isEmpty() ? path : QFileInfo(path).dir().filePath(file);
                if (!QFileInfo(target).isFile()) {
                    broken << QStringLiteral("%1/%2: %3").arg(language, name, link);
                    continue;
                }
                if (!anchor.isEmpty() && target.endsWith(QLatin1String(".html")) && !ids(readFile(target)).contains(anchor))
                    broken << QStringLiteral("%1/%2: %3 (no such anchor)").arg(language, name, link);
            }
        }
    }
    QVERIFY(count > 100);
    if (!broken.isEmpty())
        QFAIL(qPrintable(broken.join(u'\n')));
}

QTEST_GUILESS_MAIN(TestManual)
#include "tst_manual.moc"
