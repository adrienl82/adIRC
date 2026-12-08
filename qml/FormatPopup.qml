// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The formatting of the message being written: bold, italic... and the 16
// colors of the mIRC palette, for the text or its background. It never takes
// the focus, so that the input keeps its selection; opened from the keyboard
// (Ctrl+Shift+K), the input passes it the arrows and Enter (InputBar.qml).
Popup {
    id: box

    // A formatting code, as IrcFormatter has them: 0x02 bold...
    signal styleChosen(int code)
    // Colors 0 to 15, 99 for the default; -1 leaves one as it is
    signal colorChosen(int fg, int bg)
    signal plainChosen()

    // The palette, "#rrggbb" (InputFormatter.palette)
    property var colors: []
    // Opened from the keyboard: the arrows go from color to color
    property bool keyboard: false
    // The color of the arrows, and the one under the mouse: 0 to 15 for the
    // text, 16 to 31 for the background; -1 for none
    property int current: -1
    property int hovered: -1

    readonly property var names: [
        qsTr("White"), qsTr("Black"), qsTr("Blue"), qsTr("Green"), qsTr("Red"), qsTr("Brown"),
        qsTr("Magenta"), qsTr("Orange"), qsTr("Yellow"), qsTr("Light green"), qsTr("Cyan"),
        qsTr("Light cyan"), qsTr("Light blue"), qsTr("Pink"), qsTr("Grey"), qsTr("Light grey")
    ]
    readonly property var styles: [
        { code: 0x02, label: "B", name: qsTr("Bold"), keys: "Ctrl+B" },
        { code: 0x1D, label: "I", name: qsTr("Italic"), keys: "Ctrl+I" },
        { code: 0x1F, label: "U", name: qsTr("Underline"), keys: "Ctrl+U" },
        { code: 0x1E, label: "S", name: qsTr("Strikethrough"), keys: "" },
        { code: 0x11, label: "M", name: qsTr("Monospace"), keys: "" },
        { code: 0x16, label: "R", name: qsTr("Reverse colors"), keys: "Ctrl+R" }
    ]

    function openWith(fromKeyboard) {
        keyboard = fromKeyboard
        current = fromKeyboard ? 0 : -1
        open()
        tellCurrent()
    }

    // To a screen reader: the color the arrows are on (the focus stays in
    // the field). Through an item: a popup is not one.
    function tellCurrent() {
        if (keyboard && current >= 0)
            contentItem.Accessible.announce((current < 16 ? qsTr("Text color") : qsTr("Background")) + ", "
                                            + describe(current))
    }
    onCurrentChanged: if (visible) tellCurrent()

    // Eight colors a row: two rows for the text, two for the background
    function move(dx, dy) {
        const row = Math.max(0, Math.min(3, Math.floor(current / 8) + dy))
        const column = Math.max(0, Math.min(7, current % 8 + dx))
        current = row * 8 + column
    }

    function choose(slot) {
        if (slot < 16)
            colorChosen(slot, -1)
        else
            colorChosen(-1, slot - 16)
    }

    // Enter: the color of the arrows
    function chooseCurrent() {
        if (!keyboard || current < 0)
            return false
        choose(current)
        return true
    }

    function describe(slot) {
        const index = slot % 16
        return qsTr("%1 · %2").arg((index < 10 ? "0" : "") + index).arg(names[index])
    }

    padding: 12
    focus: false
    closePolicy: Popup.CloseOnPressOutsideParent
    onAboutToShow: hovered = -1

    background: Rectangle {
        color: Theme.surface
        radius: 12
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 6

        Row {
            spacing: 2

            Repeater {
                model: box.styles

                delegate: AbstractButton {
                    id: styleButton

                    required property var modelData

                    width: 30
                    height: 30
                    focusPolicy: Qt.NoFocus
                    onClicked: box.styleChosen(modelData.code)

                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: modelData.keys.length > 0
                                  ? qsTr("%1 (%2)").arg(modelData.name).arg(Theme.shortcutText(modelData.keys))
                                  : modelData.name
                    Accessible.name: ToolTip.text

                    contentItem: Item {
                        // Reverse: the letter on the color of the text
                        Rectangle {
                            anchors.centerIn: parent
                            width: 18
                            height: 18
                            radius: 4
                            visible: styleButton.modelData.code === 0x16
                            color: Theme.text
                        }
                        Text {
                            anchors.centerIn: parent
                            text: styleButton.modelData.label
                            color: styleButton.modelData.code === 0x16 ? Theme.surface : Theme.text
                            font.pixelSize: 15
                            font.bold: styleButton.modelData.code === 0x02 || styleButton.modelData.code === 0x16
                            font.italic: styleButton.modelData.code === 0x1D
                            font.underline: styleButton.modelData.code === 0x1F
                            font.strikeout: styleButton.modelData.code === 0x1E
                            font.family: styleButton.modelData.code === 0x11 ? Theme.monoFamily
                                                                              : Qt.application.font.family
                        }
                    }
                    background: Rectangle {
                        radius: 8
                        color: styleButton.hovered ? Theme.hover : "transparent"
                    }
                }
            }

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 18
                color: Theme.border
            }

            AbstractButton {
                id: plainButton
                width: plainLabel.implicitWidth + 18
                height: 30
                focusPolicy: Qt.NoFocus
                onClicked: box.plainChosen()

                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Without formatting (%1)").arg(Theme.shortcutText("Ctrl+O"))
                Accessible.name: ToolTip.text

                contentItem: Text {
                    id: plainLabel
                    text: qsTr("Plain")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.smallFontSize + 1
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: plainButton.hovered ? Theme.hover : "transparent"
                }
            }
        }

        // The text color, then the background
        Repeater {
            model: [qsTr("Text color"), qsTr("Background")]

            delegate: ColumnLayout {
                id: section

                required property string modelData
                required property int index

                Layout.fillWidth: true
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4

                    Label {
                        Layout.leftMargin: 2
                        Layout.fillWidth: true
                        text: section.modelData
                        color: Theme.textMuted
                        font.pixelSize: Theme.smallFontSize - 1
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.6
                        font.capitalization: Font.AllUppercase
                    }

                    // 99: the color of the theme
                    AbstractButton {
                        id: defaultButton
                        implicitWidth: defaultLabel.implicitWidth + 12
                        implicitHeight: 20
                        focusPolicy: Qt.NoFocus
                        onClicked: section.index === 0 ? box.colorChosen(99, -1) : box.colorChosen(-1, 99)
                        Accessible.name: section.modelData + ", " + defaultLabel.text

                        contentItem: Text {
                            id: defaultLabel
                            text: qsTr("Default")
                            color: defaultButton.hovered ? Theme.text : Theme.textSecondary
                            font.pixelSize: Theme.smallFontSize
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: 6
                            color: defaultButton.hovered ? Theme.hover : "transparent"
                        }
                    }
                }

                Grid {
                    columns: 8
                    spacing: 4

                    Repeater {
                        model: 16

                        delegate: AbstractButton {
                            id: swatch

                            required property int index
                            readonly property int slot: index + section.index * 16
                            readonly property bool marked: hovered || (box.keyboard && box.current === slot)

                            width: 26
                            height: 26
                            focusPolicy: Qt.NoFocus
                            onHoveredChanged: {
                                if (hovered)
                                    box.hovered = slot
                                else if (box.hovered === slot)
                                    box.hovered = -1
                            }
                            onClicked: box.choose(slot)
                            Accessible.name: section.modelData + ", " + box.describe(slot)

                            background: Rectangle {
                                radius: 6
                                color: box.colors[swatch.index] || "transparent"
                                border.width: swatch.marked ? 2 : 1
                                border.color: swatch.marked ? Theme.accent : Theme.swatchBorder
                            }
                        }
                    }
                }
            }
        }

        // The color under the mouse or the arrows
        Label {
            readonly property int slot: box.hovered >= 0 ? box.hovered : box.keyboard ? box.current : -1

            // As wide as the colors
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.leftMargin: 2
            Layout.topMargin: 2
            text: slot >= 0 ? box.describe(slot) : qsTr("On the selected text, or on what you type next")
            color: Theme.textSecondary
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WordWrap
        }
    }
}
