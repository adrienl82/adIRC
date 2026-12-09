// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

// adIRC as the program of the system for irc:// and ircs:// links, at the
// user's request (Preferences). Windows: the schemes' keys in the user's
// classes (HKEY_CURRENT_USER\Software\Classes\irc, ircs), with "URL
// Protocol" and shell\open\command "adIRC.exe" --profile "..." "%1". Linux: a
// desktop file of its own (x-scheme-handler/irc, ircs) made the default with
// xdg-mime. macOS: not done, the links clicked in adIRC still open in it.
class LinkHandler
{
public:
    enum State {
        Unsupported,
        // Another program, or none
        Other,
        // This adIRC, with this profile
        AdIrc,
    };

    // The program that opens the links, and its profile
    LinkHandler(const QString &program, const QString &profile);

    static bool isSupported();

    State state() const;
    // Makes adIRC the program of the links, or no longer: what it wrote
    // removed, never another program's registration
    bool set(bool on);

    // The command line of a link (Windows), the Exec of the desktop file
    // (Linux)
    QString command() const;

    // For the tests: the registry key that holds the schemes (Windows,
    // HKEY_CURRENT_USER\Software\Classes by default), the folder of the
    // desktop file (Linux), and no xdg-mime
    void setRoot(const QString &root) { m_root = root; }
    void setSystem(bool system) { m_system = system; }

    static QString desktopFileName() { return QStringLiteral("adirc-irc-links.desktop"); }

private:
    QString m_program;
    QString m_profile;
    QString m_root;
    bool m_system = true;
};
