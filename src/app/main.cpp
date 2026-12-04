// SPDX-License-Identifier: GPL-3.0-or-later
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("adIRC"));
    QGuiApplication::setApplicationName(QStringLiteral("adIRC"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ADIRC_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("adirc"));

    // "Basic" is the most customizable style: the look comes from our own QML
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("AdIrc", "Main");

    return QGuiApplication::exec();
}
