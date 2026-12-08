// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Popup {
    id: popup

    property var results: []
    property int selected: 0

    function refresh() {
        results = Client.searchBuffers(query.text)
        selected = 0
        firstTold.restart()
    }

    function spoken(result) {
        return Theme.spokenBuffer(result.name, result.type, result.unread, false, false, result.buffer.active, false)
               + ", " + result.network
    }

    // To a screen reader: where Enter goes (the focus stays in the field)
    function tellSelected() {
        firstTold.stop()
        if (selected >= 0 && selected < results.length)
            query.Accessible.announce(spoken(results[selected]))
    }

    Timer {
        id: firstTold
        interval: 500
        onTriggered: popup.tellSelected()
    }

    function choose(index) {
        if (index < 0 || index >= results.length)
            return
        Client.currentBuffer = results[index].buffer
        close()
    }

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height * 0.15)
    width: Math.min(540, parent.width - 40)
    modal: true
    focus: true
    padding: 10

    onOpened: {
        query.text = ""
        refresh()
        query.forceActiveFocus()
    }

    Overlay.modal: Rectangle { color: Theme.overlaySoft }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 8

        AppTextField {
            id: query
            Layout.fillWidth: true
            placeholderText: qsTr("Jump to a channel or conversation…")
            onTextEdited: popup.refresh()
            onAccepted: popup.choose(popup.selected)
            Keys.onDownPressed: {
                popup.selected = Math.min(popup.selected + 1, popup.results.length - 1)
                popup.tellSelected()
            }
            Keys.onUpPressed: {
                popup.selected = Math.max(popup.selected - 1, 0)
                popup.tellSelected()
            }
            Keys.onEscapePressed: popup.close()
        }

        ListView {
            id: resultList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 340)
            clip: true
            model: popup.results
            currentIndex: popup.selected
            boundsBehavior: Flickable.StopAtBounds

            delegate: ItemDelegate {
                id: item
                required property var modelData
                required property int index

                width: ListView.view.width
                height: 36
                Accessible.name: popup.spoken(modelData)
                onClicked: popup.choose(index)

                background: Rectangle {
                    radius: 8
                    color: item.index === popup.selected ? Theme.selection
                         : item.hovered ? Theme.hover : "transparent"
                }

                contentItem: RowLayout {
                    spacing: 10
                    Label {
                        text: item.modelData.type === Buffer.Server ? "⌂"
                            : item.modelData.type === Buffer.Channel ? "#" : "@"
                        color: Theme.textMuted
                        Layout.preferredWidth: 14
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Label {
                        Layout.fillWidth: true
                        text: item.modelData.name
                        color: Theme.text
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: item.modelData.unread > 0
                        text: item.modelData.unread
                        color: Theme.mention
                        font.pixelSize: Theme.smallFontSize
                    }
                    Label {
                        text: item.modelData.network
                        color: Theme.textMuted
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }
        }
    }
}
