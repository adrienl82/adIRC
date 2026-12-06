// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtCore
import QtQml
import AdIrc

// The preferences of the interface, kept in the profile's adIRC.ini. The
// notifications and the logs are the client's (Client.notifier,
// Client.loggingEnabled).
QtObject {
    // What is shown, and how
    readonly property Settings view: Settings {
        location: Client.settingsUrl
        category: "view"
        property string bufferList: "sidebar" // "sidebar" or "tabs"
        property bool showNickList: true
        property int nickColumnWidth: 150
        // Arrivals and departures shown: "all", "active" (of people who
        // spoke lately) or "none"
        property string events: "all"
        // The messages
        property int fontSize: 14
        property bool monospace: false
        // A Qt time format; empty: no time
        property string timeFormat: "HH:mm"
        property bool nickColors: true
        // "dark", "light", or "system": as the system is
        property string theme: "dark"
        // The language of the interface: "system" (the system's, if adIRC
        // speaks it, English otherwise), or a code from Client.languages
        property string language: "system"
    }

    // How the window behaves
    readonly property Settings window: Settings {
        location: Client.settingsUrl
        category: "window"
        // The close button hides adIRC in the notification area, where it
        // stays connected; Quit quits
        property bool closeToTray: true
        // The notification that says so, the first time
        property bool trayHintShown: false
    }

    readonly property int minFontSize: 11
    readonly property int maxFontSize: 22

    // The color of a nick (nickColor() of the models) in the theme, or that
    // of the text when nicks are not colored
    function nickColor(color) {
        return view.nickColors ? Theme.nickColor(color) : Theme.text
    }
}
