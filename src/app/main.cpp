// SPDX-License-Identifier: GPL-3.0-or-later
#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>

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
        QStringLiteral("profile"), QStringLiteral("Keep the settings and logs in <directory> (portable mode)."),
        QStringLiteral("directory"));
    parser.addOption(profileOption);
    parser.process(app);

    if (parser.isSet(profileOption)) {
        const QString dir = QDir(parser.value(profileOption)).absolutePath();
        QDir().mkpath(dir);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
        app.setProperty("adircProfile", dir);
    }

    // "Basic" is the most customizable style: the look comes from our own QML
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("AdIrc", "Main");

    return QGuiApplication::exec();
}
