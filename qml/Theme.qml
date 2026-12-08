// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick
import AdIrc

// The colors of the interface, dark or light (AppSettings.view.theme: "dark",
// "light", or "system" to follow the system)
QtObject {
    readonly property bool dark: AppSettings.view.theme === "light" ? false
                                 : AppSettings.view.theme === "system"
                                   ? Application.styleHints.colorScheme !== Qt.ColorScheme.Light
                                   : true

    // Surfaces
    readonly property color bg: dark ? "#15171c" : "#ffffff"
    readonly property color panel: dark ? "#1a1d23" : "#f8f9fb"
    readonly property color sidebar: dark ? "#111317" : "#eef0f4"
    readonly property color surface: dark ? "#21252e" : "#f1f3f6"
    readonly property color border: dark ? "#2a2f3a" : "#d9dde4"
    readonly property color hover: dark ? "#1c2028" : "#e5e8ee"
    readonly property color selection: dark ? "#272d3d" : "#dde3f7"
    // Tooltips: dark on a light theme too, to stand out from the white
    readonly property color tooltip: dark ? "#21252e" : "#2b303b"
    readonly property color tooltipText: dark ? "#e6e9ef" : "#f3f4f6"
    // Behind a dialog, or the quick switcher
    readonly property color overlay: dark ? "#a0000000" : "#59000000"
    readonly property color overlaySoft: dark ? "#80000000" : "#40000000"

    // Server rows and tabs stand out from their channels
    readonly property color serverRow: dark ? "#1b2131" : "#e2e7f6"
    readonly property color serverRowHover: dark ? "#222a3e" : "#d6ddf2"

    // Text
    readonly property color text: dark ? "#e6e9ef" : "#1f2430"
    readonly property color textSecondary: dark ? "#aab1c0" : "#4b5263"
    readonly property color textMuted: dark ? "#6c7383" : "#757c8a"

    // Accents
    readonly property color accent: dark ? "#7c8cff" : "#4f5bd5"
    readonly property color accentText: "#ffffff"
    readonly property color mention: dark ? "#f5a524" : "#b86e00"
    readonly property color mentionBg: dark ? "#262118" : "#fff4dc"
    readonly property color badge: dark ? "#3f4659" : "#cfd4de"
    readonly property color online: dark ? "#3ecf8e" : "#16875a"
    readonly property color offline: dark ? "#5b6272" : "#a3a9b5"
    readonly property color error: dark ? "#f26d6d" : "#d33a3a"
    readonly property color join: dark ? "#3ecf8e" : "#16875a"
    readonly property color part: dark ? "#e5866b" : "#c25530"
    // The "new messages" line
    readonly property color marker: dark ? "#f0616d" : "#e0414f"

    // In the messages: links, `code`, the matches of a search
    readonly property color link: dark ? "#7aa2f7" : "#2f62d6"
    readonly property color code: dark ? "#e5c07b" : "#a0461b"
    readonly property color codeBackground: dark ? "#2b3040" : "#eef0f4"
    readonly property color match: dark ? "#3d4475" : "#ffe58a"
    readonly property color matchText: dark ? "#ffffff" : "#1f2430"
    // Around the colors of the mIRC palette
    readonly property color swatchBorder: dark ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0, 0, 0, 0.16)

    // The colors of the nicks (nickColor() of the models) are made for a
    // dark background: on a light one, darker ones of the same hues
    readonly property var lightNickColors: ({
        "#e06c75": "#c93545", "#e5c07b": "#946400", "#98c379": "#3d7a26", "#56b6c2": "#0e7c88",
        "#61afef": "#2563c9", "#c678dd": "#9a3dbd", "#d19a66": "#a85a1c", "#7ec699": "#24804c",
        "#f78c6c": "#c94a26", "#82aaff": "#4659d0", "#c792ea": "#7e4cc0", "#ffcb6b": "#9c6a00",
        "#89ddff": "#08739f", "#f07178": "#c8325d", "#a6e22e": "#557d00", "#ff9e64": "#b85a0a"
    })

    function nickColor(color) {
        return dark ? color : (lightNickColors[String(color).toLowerCase()] || color)
    }

    // Typography
    readonly property int fontSize: 14
    readonly property int smallFontSize: 12
    readonly property string monoFamily: Qt.platform.os === "windows" ? "Consolas"
                                       : Qt.platform.os === "osx" ? "Menlo" : "monospace"
    readonly property string emojiFamily: Qt.platform.os === "windows" ? "Segoe UI Emoji"
                                        : Qt.platform.os === "osx" ? "Apple Color Emoji" : "Noto Color Emoji"

    function prefixColor(prefix) {
        switch (prefix) {
        case "~": return dark ? "#f26d6d" : "#d33a3a"
        case "&": return dark ? "#f78c6c" : "#c94a26"
        case "@": return dark ? "#3ecf8e" : "#16875a"
        case "%": return dark ? "#f5a524" : "#a36200"
        case "+": return dark ? "#61afef" : "#2563c9"
        }
        return textMuted
    }

    // The dot of a server: connected or not; a network of a bouncer, once
    // connected, as the bouncer is on it (on its way, or kept from it by an error)
    function serverDot(session, connected) {
        if (!connected || !session)
            return offline
        switch (session.bouncerState) {
        case "connecting": return mention
        case "disconnected": return session.bouncerError.length > 0 ? error : offline
        }
        return online
    }

    // What the bouncer says of its network, when not on it ("" otherwise)
    function bouncerNote(session) {
        if (!session || !session.connected)
            return ""
        switch (session.bouncerState) {
        case "connecting": return qsTr("The bouncer is connecting to this network.")
        case "disconnected":
            return session.bouncerError.length > 0
                    ? qsTr("The bouncer is not connected to this network: %1").arg(session.bouncerError)
                    : qsTr("The bouncer is not connected to this network.")
        }
        return ""
    }

    // "Ctrl+K" as the platform writes it
    function shortcutText(sequence) {
        if (!sequence)
            return sequence
        if (Qt.platform.os === "osx")
            return sequence.replace("Ctrl+", "⌘").replace("Shift+", "⇧").replace("Alt+", "⌥")
        // The name of the key in the language of the interface ("Maj")
        return sequence.replace("Shift+", qsTr("Shift", "key") + "+")
    }

    function escapeHtml(text) {
        return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;")
                           .replace(/>/g, "&gt;").replace(/"/g, "&quot;")
    }

    // A line of the logs in a list (LogHit, LogContext): who said it, then
    // its text in HTML
    function logLineHtml(kind, sender, senderColor, html) {
        const nick = "<span style=\"color:" + AppSettings.nickColor(senderColor) + "; font-weight:600\">"
                     + escapeHtml(sender) + "</span>"
        switch (kind) {
        case MessageModel.Message: return nick + "&nbsp; " + html
        case MessageModel.Action: return "• " + nick + " " + html
        case MessageModel.Notice: return "-" + nick + "- " + html
        }
        return html
    }

    // A conversation as a screen reader says it: its name, what it is, and
    // what waits there
    function spokenBuffer(name, type, unread, mention, muted, active, folded) {
        const parts = [name]
        if (type === Buffer.Server) {
            parts.push(active ? qsTr("connected") : qsTr("not connected"))
            if (folded)
                parts.push(qsTr("folded"))
        } else if (type === Buffer.Query) {
            parts.push(qsTr("private conversation"))
        } else if (!active) {
            parts.push(qsTr("not joined"))
        }
        if (unread > 0)
            parts.push(qsTr("%1 unread").arg(unread))
        if (mention)
            parts.push(qsTr("mentions you"))
        if (muted)
            parts.push(qsTr("muted"))
        return parts.join(", ")
    }

    // A line as a screen reader says it (MessageModel::spokenText): who and
    // what, its text without formatting
    function spokenLine(kind, sender, text) {
        if (!sender)
            return text
        switch (kind) {
        case MessageModel.Message: return qsTranslate("MessageModel", "%1: %2").arg(sender).arg(text)
        case MessageModel.Action: return sender + " " + text
        case MessageModel.Notice: return qsTranslate("MessageModel", "Notice from %1: %2").arg(sender).arg(text)
        }
        return text
    }

    // Day separators: "Today", "Yesterday" or the full date
    function dayLabel(time) {
        const day = new Date(time)
        const now = new Date()
        const start = d => new Date(d.getFullYear(), d.getMonth(), d.getDate()).getTime()
        const days = Math.round((start(now) - start(day)) / 86400000)
        if (days === 0)
            return qsTr("Today")
        if (days === 1)
            return qsTr("Yesterday")
        return day.toLocaleDateString(Qt.locale(), Locale.LongFormat)
    }
}
