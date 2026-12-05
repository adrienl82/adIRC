// SPDX-License-Identifier: GPL-3.0-or-later
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QStandardPaths>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("adIRC"));
    QGuiApplication::setApplicationName(QStringLiteral("adIRC"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ADIRC_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("adirc"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("adIRC, a modern IRC client"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption profileOption(
        QStringLiteral("profile"),
        QStringLiteral("Use the profile (settings and logs) in <directory>/adIRC rather than the default one."),
        QStringLiteral("directory"));
    parser.addOption(profileOption);
    parser.process(app);

    // The profile: one folder with the settings (adIRC.ini) and the logs.
    // By default the user's application data, like HexChat: %APPDATA%/adIRC
    // on Windows, ~/.config/adIRC on Linux, ~/Library/Application Support/adIRC
    // on macOS.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QString base;
    if (parser.isSet(profileOption))
        base = QDir(parser.value(profileOption)).absolutePath();
#ifdef Q_OS_MACOS
    else
        base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#endif
    if (!base.isEmpty())
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, base);
    const QString profile = QFileInfo(QSettings().fileName()).absolutePath();
    QDir().mkpath(profile);
    app.setProperty("adircProfile", profile);

    // "Basic" is the most customizable style: the look comes from our own QML
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("AdIrc", "Main");

    return QGuiApplication::exec();
}
