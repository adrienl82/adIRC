// SPDX-License-Identifier: GPL-3.0-or-later
#include "linkhandler.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#endif

namespace {
const QStringList kSchemes{QStringLiteral("irc"), QStringLiteral("ircs")};
}

LinkHandler::LinkHandler(const QString &program, const QString &profile)
    : m_program(QDir::toNativeSeparators(program))
    , m_profile(QDir::toNativeSeparators(profile))
{
#if defined(Q_OS_WIN)
    m_root = QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes");
#elif !defined(Q_OS_MACOS)
    m_root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/applications");
    // An AppImage: the image, not the program inside it, which changes
    const QString image = qEnvironmentVariable("APPIMAGE");
    if (!image.isEmpty())
        m_program = image;
#endif
}

bool LinkHandler::isSupported()
{
#ifdef Q_OS_MACOS
    return false;
#else
    return true;
#endif
}

QString LinkHandler::command() const
{
#ifdef Q_OS_WIN
    return QStringLiteral("\"%1\" --profile \"%2\" \"%3\"").arg(m_program, m_profile, QStringLiteral("%1"));
#else
    // Desktop Entry: quoted arguments, without the field code
    auto quote = [](QString s) {
        s.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\"")).replace(u'`', QStringLiteral("\\`"))
            .replace(u'$', QStringLiteral("\\$"));
        return u'"' + s + u'"';
    };
    return quote(m_program) + QStringLiteral(" --profile ") + quote(m_profile) + QStringLiteral(" %u");
#endif
}

LinkHandler::State LinkHandler::state() const
{
#if defined(Q_OS_MACOS)
    return Unsupported;
#elif defined(Q_OS_WIN)
    QSettings classes(m_root, QSettings::NativeFormat);
    for (const QString &scheme : kSchemes) {
        if (classes.value(scheme + QStringLiteral("/shell/open/command/Default")).toString() != command())
            return Other;
    }
    return AdIrc;
#else
    QFile file(QDir(m_root).filePath(desktopFileName()));
    if (!file.open(QIODevice::ReadOnly) || !QString::fromUtf8(file.readAll()).contains(QStringLiteral("Exec=") + command()))
        return Other;
    if (m_system) {
        for (const QString &scheme : kSchemes) {
            QProcess xdg;
            xdg.start(QStringLiteral("xdg-mime"),
                      {QStringLiteral("query"), QStringLiteral("default"), QStringLiteral("x-scheme-handler/") + scheme});
            if (!xdg.waitForFinished(5000) || QString::fromUtf8(xdg.readAllStandardOutput()).trimmed() != desktopFileName())
                return Other;
        }
    }
    return AdIrc;
#endif
}

bool LinkHandler::set(bool on)
{
#if defined(Q_OS_MACOS)
    Q_UNUSED(on)
    return false;
#elif defined(Q_OS_WIN)
    QSettings classes(m_root, QSettings::NativeFormat);
    for (const QString &scheme : kSchemes) {
        classes.beginGroup(scheme);
        if (on) {
            classes.setValue(QStringLiteral("Default"), QStringLiteral("URL:IRC Protocol"));
            classes.setValue(QStringLiteral("URL Protocol"), QString());
            classes.setValue(QStringLiteral("DefaultIcon/Default"), m_program + QStringLiteral(",0"));
            classes.setValue(QStringLiteral("shell/open/command/Default"), command());
        } else if (classes.value(QStringLiteral("shell/open/command/Default")).toString() == command()) {
            // Only what this adIRC wrote
            classes.remove(QString());
        }
        classes.endGroup();
    }
    classes.sync();
    if (m_system)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_DWORD | SHCNF_FLUSH, nullptr, nullptr);
    return classes.status() == QSettings::NoError && state() == (on ? AdIrc : Other);
#else
    const QString path = QDir(m_root).filePath(desktopFileName());
    if (!on) {
        if (state() == AdIrc || QFile::exists(path))
            QFile::remove(path);
        return !QFile::exists(path);
    }
    QDir().mkpath(m_root);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QStringLiteral("[Desktop Entry]\n"
                              "Type=Application\n"
                              "Name=adIRC\n"
                              "Comment=Opens irc:// and ircs:// links in adIRC\n"
                              "Icon=adirc\n"
                              "Exec=%1\n"
                              "MimeType=x-scheme-handler/irc;x-scheme-handler/ircs;\n"
                              "NoDisplay=true\n")
                   .arg(command())
                   .toUtf8());
    if (!file.commit())
        return false;
    if (m_system) {
        QProcess::execute(QStringLiteral("xdg-mime"), {QStringLiteral("default"), desktopFileName(),
                                                      QStringLiteral("x-scheme-handler/irc"),
                                                      QStringLiteral("x-scheme-handler/ircs")});
    }
    return state() == AdIrc;
#endif
}
