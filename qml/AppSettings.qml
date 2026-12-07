// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtCore
import QtQml
import AdIrc

// The preferences of the interface, kept in the profile's adIRC.ini. The
// notifications and the logs are the client's (Client.notifier,
// Client.loggingEnabled).
//
// When Settings finds a key missing from adIRC.ini, it writes its
// properties as they are at that moment: those it reads afterwards still
// have their default values, which would replace what adIRC.ini has (a
// theme, a language) at the next start. Each Settings here says a property
// changed once all are read, to have them written as read.
QtObject {
    // What is shown, and how
    readonly property Settings view: Settings {
        location: Client.settingsUrl
        category: "view"
        property string bufferList: "sidebar" // "sidebar" or "tabs"
        property bool showNickList: true
        property int nickColumnWidth: 150
        // The members of a channel: "status" (by rank, then name),
        // "sections" (the same, under the title of each rank), "name", or
        // "present" (the away ones at the end)
        property string memberSort: "status"
        // Arrivals and departures shown: "all", "active" (of people who
        // spoke lately) or "none"
        property string events: "all"
        // The messages
        property int fontSize: 14
        property bool monospace: false
        // A Qt time format; empty: no time
        property string timeFormat: "HH:mm"
        property bool nickColors: true
        // A Preview button on the messages with links: nothing is loaded
        // before it is clicked
        property bool linkPreviews: true
        // Who is writing, under the input field (IRCv3 typing)
        property bool showTyping: true
        // "dark", "light", or "system": as the system is
        property string theme: "dark"
        // The language of the interface: "system" (the system's, if adIRC
        // speaks it, English otherwise), or a code from Client.languages
        property string language: "system"

        Component.onCompleted: bufferListChanged()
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

        Component.onCompleted: closeToTrayChanged()
    }

    // How the messages written are sent
    readonly property Settings input: Settings {
        location: Client.settingsUrl
        category: "input"
        // More than linesWithoutAsking lines at once (a paste): asked first
        property bool confirmLines: true
        // The others told that the user is writing, never what (IRCv3 typing)
        property bool sendTyping: true

        Component.onCompleted: confirmLinesChanged()
    }
    // Three lines: what many channels allow before a paste site
    readonly property int linesWithoutAsking: 3

    readonly property int minFontSize: 11
    readonly property int maxFontSize: 22

    // The color of a nick (nickColor() of the models) in the theme, or that
    // of the text when nicks are not colored
    function nickColor(color) {
        return view.nickColors ? Theme.nickColor(color) : Theme.text
    }
}
