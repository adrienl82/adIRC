// SPDX-License-Identifier: GPL-3.0-or-later
// adIRC as the program of irc:// links: what it writes, reads and removes,
// under a key (Windows) or a folder of the tests, never the user's own
#include "linkhandler.h"

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

class TestLinkHandler : public QObject
{
    Q_OBJECT

private:
#ifdef Q_OS_WIN
    const QString m_root = QStringLiteral("HKEY_CURRENT_USER\\Software\\adIRC-tests\\Classes");
#else
    QTemporaryDir m_dir;
#endif

    LinkHandler handler(const QString &program = QStringLiteral("C:/Program Files/adIRC/bin/adIRC.exe"),
                        const QString &profile = QStringLiteral("C:/Users/maya/AppData/Roaming/adIRC"))
    {
        LinkHandler h(program, profile);
#ifdef Q_OS_WIN
        h.setRoot(m_root);
#else
        h.setRoot(m_dir.path());
#endif
        h.setSystem(false);
        return h;
    }

    void clear()
    {
#ifdef Q_OS_WIN
        QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software"), QSettings::NativeFormat).remove(QStringLiteral("adIRC-tests"));
#endif
    }

private slots:
    void init() { clear(); }
    void cleanupTestCase() { clear(); }

    void setAndUnset()
    {
        if (!LinkHandler::isSupported())
            QSKIP("Not done on this system");
        LinkHandler h = handler();
        QCOMPARE(h.state(), LinkHandler::Other);
        QVERIFY(h.set(true));
        QCOMPARE(h.state(), LinkHandler::AdIrc);
#ifdef Q_OS_WIN
        QSettings classes(m_root, QSettings::NativeFormat);
        for (const QString scheme : {QStringLiteral("irc"), QStringLiteral("ircs")}) {
            QCOMPARE(classes.value(scheme + QStringLiteral("/Default")).toString(), QStringLiteral("URL:IRC Protocol"));
            QVERIFY(classes.contains(scheme + QStringLiteral("/URL Protocol")));
            QCOMPARE(classes.value(scheme + QStringLiteral("/shell/open/command/Default")).toString(),
                     QStringLiteral("\"C:\\Program Files\\adIRC\\bin\\adIRC.exe\" --profile "
                                    "\"C:\\Users\\maya\\AppData\\Roaming\\adIRC\" \"%1\""));
            QCOMPARE(classes.value(scheme + QStringLiteral("/DefaultIcon/Default")).toString(),
                     QStringLiteral("C:\\Program Files\\adIRC\\bin\\adIRC.exe,0"));
        }
#else
        QFile file(m_dir.filePath(LinkHandler::desktopFileName()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains(QStringLiteral("MimeType=x-scheme-handler/irc;x-scheme-handler/ircs;")));
        QVERIFY(text.contains(QStringLiteral("Exec=") + h.command()));
        QVERIFY(h.command().endsWith(QStringLiteral(" %u")));
        file.close();
#endif
        // Another profile is another handler
        QCOMPARE(handler(QStringLiteral("C:/Program Files/adIRC/bin/adIRC.exe"), QStringLiteral("D:/adirc-test")).state(),
                 LinkHandler::Other);
        QVERIFY(h.set(false));
        QCOMPARE(h.state(), LinkHandler::Other);
#ifdef Q_OS_WIN
        QVERIFY(!QSettings(m_root, QSettings::NativeFormat).contains(QStringLiteral("irc/Default")));
#else
        QVERIFY(!QFile::exists(m_dir.filePath(LinkHandler::desktopFileName())));
#endif
    }

#ifdef Q_OS_WIN
    // Another program's registration stays
    void othersLeftAlone()
    {
        QSettings classes(m_root, QSettings::NativeFormat);
        classes.setValue(QStringLiteral("irc/shell/open/command/Default"), QStringLiteral("\"C:\\HexChat\\hexchat.exe\" --url=\"%1\""));
        classes.sync();
        LinkHandler h = handler();
        QCOMPARE(h.state(), LinkHandler::Other);
        QVERIFY(h.set(false));
        QCOMPARE(QSettings(m_root, QSettings::NativeFormat).value(QStringLiteral("irc/shell/open/command/Default")).toString(),
                 QStringLiteral("\"C:\\HexChat\\hexchat.exe\" --url=\"%1\""));
    }
#endif
};

QTEST_GUILESS_MAIN(TestLinkHandler)
#include "tst_linkhandler.moc"
