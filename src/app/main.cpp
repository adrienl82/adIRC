// SPDX-License-Identifier: GPL-3.0-or-later
#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QStandardPaths>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    // No organization name: Qt would put it before the application name in
    // every folder it uses (%LOCALAPPDATA%/adIRC/adIRC/cache). The settings
    // are read from the profile's own file instead (ClientController).
    QGuiApplication::setApplicationName(QStringLiteral("adIRC"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ADIRC_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("adirc"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("adIRC, a modern IRC client"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption profileOption(
        QStringLiteral("profile"),
        QStringLiteral("Use the profile (settings and logs) in <directory> rather than the default one."),
        QStringLiteral("directory"));
    parser.addOption(profileOption);
    parser.process(app);

    // The profile: one folder with the settings (adIRC.ini) and the logs.
    // By default in the user's application data, like HexChat: %APPDATA%/adIRC
    // on Windows, ~/Library/Application Support/adIRC on macOS, ~/.config/adIRC
    // on Linux.
    QString profile;
    if (parser.isSet(profileOption)) {
        profile = QDir(parser.value(profileOption)).absolutePath();
    } else {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        profile = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#else
        profile = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
#endif
    }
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
