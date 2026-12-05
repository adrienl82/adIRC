// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

QtObject {
    // Surfaces
    readonly property color bg: "#15171c"
    readonly property color panel: "#1a1d23"
    readonly property color sidebar: "#111317"
    readonly property color surface: "#21252e"
    readonly property color border: "#2a2f3a"
    readonly property color hover: "#1c2028"
    readonly property color selection: "#272d3d"

    // Server rows and tabs stand out from their channels
    readonly property color serverRow: "#1b2131"
    readonly property color serverRowHover: "#222a3e"

    // Text
    readonly property color text: "#e6e9ef"
    readonly property color textSecondary: "#aab1c0"
    readonly property color textMuted: "#6c7383"

    // Accents
    readonly property color accent: "#7c8cff"
    readonly property color accentText: "#ffffff"
    readonly property color mention: "#f5a524"
    readonly property color mentionBg: "#262118"
    readonly property color badge: "#3f4659"
    readonly property color online: "#3ecf8e"
    readonly property color offline: "#5b6272"
    readonly property color error: "#f26d6d"
    readonly property color join: "#3ecf8e"
    readonly property color part: "#e5866b"
    // The "new messages" line
    readonly property color marker: "#f0616d"

    // Typography
    readonly property int fontSize: 14
    readonly property int smallFontSize: 12
    readonly property string monoFamily: Qt.platform.os === "windows" ? "Consolas"
                                       : Qt.platform.os === "osx" ? "Menlo" : "monospace"
    readonly property string emojiFamily: Qt.platform.os === "windows" ? "Segoe UI Emoji"
                                        : Qt.platform.os === "osx" ? "Apple Color Emoji" : "Noto Color Emoji"

    function prefixColor(prefix) {
        switch (prefix) {
        case "~": return "#f26d6d"
        case "&": return "#f78c6c"
        case "@": return "#3ecf8e"
        case "%": return "#f5a524"
        case "+": return "#61afef"
        }
        return textMuted
    }

    // "Ctrl+K" as the platform writes it
    function shortcutText(sequence) {
        if (Qt.platform.os !== "osx" || !sequence)
            return sequence
        return sequence.replace("Ctrl+", "⌘").replace("Shift+", "⇧").replace("Alt+", "⌥")
    }

    function escapeHtml(text) {
        return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;")
                           .replace(/>/g, "&gt;").replace(/"/g, "&quot;")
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
