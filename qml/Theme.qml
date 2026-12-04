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

    // Typography
    readonly property int fontSize: 14
    readonly property int smallFontSize: 12
    readonly property string monoFamily: Qt.platform.os === "windows" ? "Consolas"
                                       : Qt.platform.os === "osx" ? "Menlo" : "monospace"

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
}
