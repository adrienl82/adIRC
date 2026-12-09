// SPDX-License-Identifier: GPL-3.0-or-later
#include "hexchatlog.h"
#include "language.h"
#include "linkpreviewer.h"
#include "logstore.h"
#include "mentionbadge.h"
#include "ircurl.h"
#include "singleinstance.h"

#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QStandardPaths>

#include <cstdio>
#include <cstring>
#include <memory>

#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

bool hasArgument(int argc, char *argv[], const char *name)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], name) == 0)
            return true;
    }
    return false;
}

// adIRC is a GUI program: on Windows, the commands that print text write to
// the console they were started from (start /wait adIRC.exe ...)
void attachConsole()
{
#ifdef Q_OS_WIN
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((out == nullptr || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
    }
#endif
}

void say(const QString &text)
{
    std::fputs(text.toLocal8Bit().append('\n').constData(), stdout);
    std::fflush(stdout);
}

QString native(const QString &path)
{
    return QDir::toNativeSeparators(path);
}

// An error at startup: adIRC was started from the desktop, there is no console
void complain(const QString &text)
{
#ifdef Q_OS_WIN
    MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()), L"adIRC", MB_OK | MB_ICONWARNING);
#else
    std::fputs(text.toLocal8Bit().append('\n').constData(), stderr);
#endif
}

bool openLogs(const QString &profile, LogStore &store)
{
    const QSettings settings(QDir(profile).filePath(QStringLiteral("adIRC.ini")), QSettings::IniFormat);
    if (!settings.value(QStringLiteral("logging/enabled"), true).toBool()) {
        say(QStringLiteral("Logs are disabled in this profile ([logging] enabled=false in adIRC.ini)."));
        return false;
    }
    const QString path = QDir(profile).filePath(QStringLiteral("logs.sqlite"));
    if (!store.open(path)) {
        say(QStringLiteral("Cannot open %1: %2").arg(native(path), store.lastError()));
        return false;
    }
    return true;
}

// --import-hexchat [folder]
int importHexChat(const QString &profile, const QString &folderArgument)
{
    const QString folder =
        folderArgument.isEmpty() ? HexChatImport::defaultFolder() : QDir(folderArgument).absolutePath();
    if (folder.isEmpty()) {
        say(QStringLiteral("HexChat's folder was not found: give it after --import-hexchat."));
        return 1;
    }

    HexChatImportOptions options;
    options.folder = folder;
    // The networks of the profile, to file each HexChat network under the
    // same log key as adIRC's own lines
    QSettings settings(QDir(profile).filePath(QStringLiteral("adIRC.ini")), QSettings::IniFormat);
    const int count = settings.beginReadArray(QStringLiteral("servers"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        const QString host = settings.value(QStringLiteral("host")).toString().trimmed().toLower();
        const QString key = settings.value(QStringLiteral("logKey")).toString().trimmed();
        if (!host.isEmpty())
            options.networkKeys.insert(host, key.isEmpty() ? host : key);
        const QString nick = settings.value(QStringLiteral("nick")).toString().trimmed();
        if (!nick.isEmpty())
            options.ownNicks << nick;
    }
    settings.endArray();

    LogStore store;
    if (!openLogs(profile, store))
        return 1;
    say(QStringLiteral("Importing the HexChat logs of %1 into %2").arg(native(folder), native(QDir(profile).path())));
    const HexChatImportResult result =
        HexChatImport::run(store, options, [](const QString &file, int done, int total) {
            if (!file.isEmpty())
                say(QStringLiteral("[%1/%2] %3").arg(done + 1).arg(total).arg(file));
        });
    for (const QString &network : result.networks)
        say(QStringLiteral("Network %1").arg(network));
    if (!result.ok) {
        say(QStringLiteral("Error: %1").arg(result.error));
        return 1;
    }
    say(QStringLiteral("%1 lines imported from %2 conversations.").arg(result.imported).arg(result.files));
    if (result.alreadyImported > 0)
        say(QStringLiteral("%1 lines had already been imported.").arg(result.alreadyImported));
    if (result.overlapping > 0) {
        say(QStringLiteral("%1 lines left out: adIRC had logged these conversations itself from then on.")
                .arg(result.overlapping));
    }
    return 0;
}

// --remove-imported-logs
int removeImportedLogs(const QString &profile)
{
    LogStore store;
    if (!openLogs(profile, store))
        return 1;
    const qint64 removed = store.removeOrigin(LogOrigin::HexChat, HexChatImport::metaPrefix());
    if (removed < 0) {
        say(QStringLiteral("Error: %1").arg(store.lastError()));
        return 1;
    }
    store.checkpoint();
    say(QStringLiteral("%1 imported lines removed.").arg(removed));
    return 0;
}

} // namespace

int main(int argc, char *argv[])
{
    // The commands that only work on the profile need no window
    const bool command = hasArgument(argc, argv, "--import-hexchat") || hasArgument(argc, argv, "--remove-imported-logs");
    const std::unique_ptr<QCoreApplication> app(command ? new QCoreApplication(argc, argv)
                                                        : new QGuiApplication(argc, argv));
    // No organization name: Qt would put it before the application name in
    // every folder it uses (%LOCALAPPDATA%/adIRC/adIRC/cache). The settings
    // are read from the profile's own file instead (ClientController).
    QCoreApplication::setApplicationName(QStringLiteral("adIRC"));
    QCoreApplication::setApplicationVersion(QStringLiteral(ADIRC_VERSION));
    if (!command) {
        QGuiApplication::setDesktopFileName(QStringLiteral("adirc"));
        QIcon icon;
        for (int size : {16, 20, 24, 32, 40, 48, 64, 128, 256})
            icon.addFile(QStringLiteral(":/icons/adirc-%1.png").arg(size), QSize(size, size));
        QGuiApplication::setWindowIcon(icon);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("adIRC, a modern IRC client"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption profileOption(
        QStringLiteral("profile"),
        QStringLiteral("Use the profile (settings and logs) in <directory> rather than the default one."),
        QStringLiteral("directory"));
    const QCommandLineOption importOption(
        QStringLiteral("import-hexchat"),
        QStringLiteral("Import HexChat's channel and private conversation logs into the profile's logs, then quit. "
                       "HexChat's folder can follow (default: the one of this user)."));
    const QCommandLineOption removeOption(
        QStringLiteral("remove-imported-logs"),
        QStringLiteral("Remove the lines imported from HexChat from the profile's logs, then quit."));
    parser.addOption(profileOption);
    parser.addOption(importOption);
    parser.addOption(removeOption);
    parser.addPositionalArgument(QStringLiteral("hexchat-folder"),
                                 QStringLiteral("With --import-hexchat: HexChat's folder (the one with logs/)."),
                                 QStringLiteral("[hexchat-folder]"));
    parser.addPositionalArgument(QStringLiteral("link"),
                                 QStringLiteral("An irc:// or ircs:// link to open: its channel joined, or the "
                                                "network proposed when adIRC does not know it."),
                                 QStringLiteral("[link]"));
    if (command)
        attachConsole();
    parser.process(*app);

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

    if (parser.isSet(removeOption))
        return removeImportedLogs(profile);
    if (parser.isSet(importOption))
        return importHexChat(profile, parser.positionalArguments().value(0));

    // One adIRC per profile: started again, it brings back the one running
    // An irc:// link (the system opening one with adIRC)
    QString link;
    for (const QString &argument : parser.positionalArguments()) {
        if (IrcUrl::isIrcUrl(argument))
            link = argument;
    }
    SingleInstance instance(profile);
    switch (instance.claim(10000, link)) {
    case SingleInstance::Claim::Primary:
        break;
    case SingleInstance::Claim::Shown:
        return 0;
    case SingleInstance::Claim::NoAnswer:
        complain(QStringLiteral("adIRC is already running with the profile %1, but it does not answer. "
                                "Quit it, or end it in the Task Manager, then start adIRC again.")
                     .arg(native(profile)));
        return 1;
    }

    app->setProperty("adircProfile", profile);

    // "Basic" is the most customizable style: the look comes from our own QML
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // The language of the interface (Preferences › Window), before any text
    // is made
    Language::apply(QSettings(QDir(profile).filePath(QStringLiteral("adIRC.ini")), QSettings::IniFormat)
                        .value(QStringLiteral("view/language"))
                        .toString());

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("adirc"), new BadgeImageProvider);
    engine.addImageProvider(QStringLiteral("preview"), new PreviewImageProvider);
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, app.get(), [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("AdIrc", "Main");
    // Qt's texts in the language applied above, not in the system's
    Language::removeTranslationsOf(&engine);
    auto openLink = [&engine](const QString &url) {
        const QList<QObject *> roots = engine.rootObjects();
        if (!roots.isEmpty())
            QMetaObject::invokeMethod(roots.constFirst(), "openLink", Qt::QueuedConnection, Q_ARG(QVariant, url));
    };
    QObject::connect(&instance, &SingleInstance::linkRequested, &engine, openLink);
    if (!link.isEmpty())
        openLink(link);
    QObject::connect(&instance, &SingleInstance::showRequested, &engine, [&engine] {
        const QList<QObject *> roots = engine.rootObjects();
        if (!roots.isEmpty())
            QMetaObject::invokeMethod(roots.constFirst(), "bringToFront");
    });

    return QCoreApplication::exec();
}
