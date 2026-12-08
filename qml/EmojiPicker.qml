// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc
import "emoji.js" as EmojiData

// Emoji to put in a message: the recently used ones, by category, or found by
// name. A click inserts the emoji and leaves the box open.
Popup {
    id: picker

    signal picked(string emoji)

    // Index in EmojiData.groups; -1: the recently used ones
    property int group: -1
    property string hoveredEmoji: ""
    property string hoveredName: ""
    // The recent ones as they were when the box opened: they do not move
    // under the mouse
    property var recentShown: []

    readonly property int columns: 9
    readonly property int cell: 38
    // Windows' emoji font draws no country flags
    readonly property bool flags: Qt.platform.os !== "windows"
    readonly property var names: {
        const out = {}
        for (const g of EmojiData.groups)
            for (const item of g.items)
                out[item[0]] = item[1]
        return out
    }
    readonly property var shown: {
        const query = search.text.trim().toLowerCase()
        if (query.length > 0) {
            const out = []
            for (const g of EmojiData.groups)
                for (const item of g.items)
                    if ((flags || item.length < 3) && item[1].toLowerCase().indexOf(query) >= 0)
                        out.push(item)
            return out
        }
        if (group < 0)
            return recentShown.map(e => [e, names[e] || ""])
        return EmojiData.groups[group].items.filter(item => flags || item.length < 3)
    }

    function groupName(index) {
        switch (index < 0 ? "" : EmojiData.groups[index].name) {
        case "": return qsTr("Recently used")
        case "Smileys": return qsTr("Smileys and emotions")
        case "People": return qsTr("People")
        case "Animals and nature": return qsTr("Animals and nature")
        case "Food and drink": return qsTr("Food and drink")
        case "Travel and places": return qsTr("Travel and places")
        case "Activities": return qsTr("Activities")
        case "Objects": return qsTr("Objects")
        case "Symbols": return qsTr("Symbols")
        case "Flags": return qsTr("Flags")
        }
        return EmojiData.groups[index].name
    }

    function recentList() {
        return settings.recent.length > 0 ? settings.recent.split(" ") : []
    }

    function choose(emoji) {
        settings.recent = [emoji].concat(recentList().filter(e => e !== emoji)).slice(0, 36).join(" ")
        picked(emoji)
    }

    function showGroup(index) {
        group = index
        search.text = ""
        grid.positionViewAtBeginning()
    }

    padding: 10
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    onAboutToShow: {
        recentShown = recentList()
        if (group < 0 && recentShown.length === 0)
            group = 0
        search.text = ""
        hoveredEmoji = ""
        hoveredName = ""
        grid.positionViewAtBeginning()
    }
    onOpened: search.forceActiveFocus()

    Settings {
        id: settings
        location: Client.settingsUrl
        category: "emoji"
        property string recent: ""
    }

    background: Rectangle {
        color: Theme.surface
        radius: 12
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 8

        AppTextField {
            id: search
            Layout.fillWidth: true
            placeholderText: qsTr("Search emoji")
            onAccepted: if (picker.shown.length > 0) picker.choose(picker.shown[0][0])
            // To a screen reader: the first one found, which Enter picks
            onTextEdited: firstFound.restart()

            Timer {
                id: firstFound
                interval: 500
                onTriggered: if (search.activeFocus && search.text.trim().length > 0)
                                 search.Accessible.announce(picker.shown.length > 0
                                                            ? picker.shown[0][0] + " " + picker.shown[0][1]
                                                            : qsTr("No emoji found"))
            }
        }

        // Categories
        Row {
            spacing: 0

            Repeater {
                model: [-1].concat(EmojiData.groups.map((g, i) => i))

                delegate: AbstractButton {
                    id: tab

                    required property int modelData
                    readonly property bool current: picker.group === modelData && search.text.length === 0

                    width: 35
                    height: 34
                    focusPolicy: Qt.NoFocus
                    enabled: modelData >= 0 || picker.recentShown.length > 0
                    onClicked: picker.showGroup(modelData)

                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: picker.groupName(modelData)
                    Accessible.name: ToolTip.text

                    contentItem: Text {
                        text: tab.modelData < 0 ? "🕘" : EmojiData.groups[tab.modelData].icon
                        font.family: Theme.emojiFamily
                        font.pixelSize: 18
                        opacity: !tab.enabled ? 0.3 : tab.current || tab.hovered ? 1 : 0.7
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: 8
                        color: tab.current ? Theme.selection : tab.hovered ? Theme.hover : "transparent"
                    }
                }
            }
        }

        Label {
            Layout.leftMargin: 4
            text: search.text.trim().length > 0 ? qsTr("Results") : picker.groupName(picker.group)
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize - 1
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
            font.capitalization: Font.AllUppercase
        }

        GridView {
            id: grid
            Layout.preferredWidth: picker.columns * picker.cell + 10
            Layout.preferredHeight: 6 * picker.cell
            clip: true
            cellWidth: picker.cell
            cellHeight: picker.cell
            model: picker.shown
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: AbstractButton {
                id: cellItem

                required property var modelData

                width: picker.cell
                height: picker.cell
                focusPolicy: Qt.NoFocus
                onHoveredChanged: if (hovered) {
                    picker.hoveredEmoji = modelData[0]
                    picker.hoveredName = modelData[1]
                }
                onClicked: picker.choose(modelData[0])
                Accessible.name: modelData[1]

                contentItem: Text {
                    text: cellItem.modelData[0]
                    font.family: Theme.emojiFamily
                    font.pixelSize: 24
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: cellItem.hovered ? Theme.hover : "transparent"
                }
            }

            Label {
                anchors.centerIn: parent
                visible: grid.count === 0
                text: qsTr("No emoji found")
                color: Theme.textMuted
            }
        }

        // The emoji under the mouse
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            spacing: 10

            Text {
                Layout.preferredWidth: 32
                text: picker.hoveredEmoji
                font.family: Theme.emojiFamily
                font.pixelSize: 26
                horizontalAlignment: Text.AlignHCenter
            }
            Label {
                Layout.fillWidth: true
                text: picker.hoveredName
                color: Theme.textSecondary
                elide: Text.ElideRight
            }
        }
    }
}
