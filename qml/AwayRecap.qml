// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// What the others said while the user was away (Client.away.recap), shown on
// their return: the conversations, those with mentions first, then the
// private ones; a click shows one. It takes no focus and stays until closed,
// so that writing goes on in the input.
Popup {
    id: recap
    objectName: "awayRecap"

    // The mentions panel asked for
    signal mentionsRequested()

    readonly property var entries: Client.away.recap
    readonly property int shownMax: 8
    readonly property bool severalNetworks: {
        const networks = {}
        for (let i = 0; i < entries.length; ++i)
            networks[entries[i].network] = true
        return Object.keys(networks).length > 1
    }
    readonly property bool anyMention: {
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].mentions > 0 || entries[i].private)
                return true
        }
        return false
    }

    // A time of the recap, with its day when it is not today
    function when(date) {
        const time = Qt.formatTime(date, AppSettings.view.timeFormat.length > 0 ? AppSettings.view.timeFormat : "HH:mm")
        const today = new Date()
        if (date.getFullYear() === today.getFullYear() && date.getMonth() === today.getMonth()
                && date.getDate() === today.getDate())
            return time
        return date.toLocaleDateString(Qt.locale(), Locale.ShortFormat) + " " + time
    }

    width: 360
    padding: 0
    focus: false
    closePolicy: Popup.NoAutoClose
    onClosed: Client.away.dismissRecap()

    background: Rectangle {
        color: Theme.surface
        radius: 12
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 12
            Layout.bottomMargin: 6
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    text: qsTr("While you were away")
                    color: Theme.text
                    font.pixelSize: Theme.fontSize + 1
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    text: recap.entries.length > 0 ? qsTr("From %1 to %2").arg(recap.when(Client.away.recapSince))
                                                                            .arg(recap.when(Client.away.recapUntil))
                                                   : ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideRight
                }
            }
            AbstractButton {
                id: closeButton
                objectName: "closeRecap"
                Layout.alignment: Qt.AlignTop
                implicitWidth: 28
                implicitHeight: 28
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onClicked: recap.close()
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Close")
                Accessible.name: ToolTip.text
                contentItem: Text {
                    text: "✕"
                    color: closeButton.hovered ? Theme.text : Theme.textMuted
                    font.pixelSize: Theme.smallFontSize + 1
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: closeButton.hovered ? Theme.hover : "transparent"
                }
            }
        }

        Repeater {
            model: recap.entries.slice(0, recap.shownMax)

            delegate: AbstractButton {
                id: row
                required property var modelData
                // Private, or the network when there are several
                readonly property string place: modelData.private
                                                ? (recap.severalNetworks ? qsTr("Private, on %1").arg(modelData.networkName)
                                                                         : qsTr("Private"))
                                                : recap.severalNetworks ? modelData.networkName : ""
                Accessible.name: [modelData.conversation, place,
                                  modelData.mentions > 0 ? qsTr("Mentions: %1").arg(modelData.mentions) : "",
                                  qsTr("Messages: %1").arg(modelData.messages)].filter(part => part.length > 0).join(", ")
                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                implicitHeight: 44
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onClicked: {
                    Client.openLogBuffer(row.modelData.network, row.modelData.conversation)
                    recap.close()
                }

                background: Rectangle {
                    radius: 8
                    color: row.hovered ? Theme.hover : "transparent"
                }
                contentItem: RowLayout {
                    spacing: 10

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 10
                        spacing: 1

                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.conversation
                            color: Theme.text
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: row.place
                            color: Theme.textMuted
                            font.pixelSize: Theme.smallFontSize
                            elide: Text.ElideRight
                        }
                    }
                    ColumnLayout {
                        Layout.rightMargin: 10
                        spacing: 1

                        Label {
                            Layout.alignment: Qt.AlignRight
                            visible: row.modelData.mentions > 0
                            text: qsTr("Mentions: %1").arg(row.modelData.mentions)
                            color: Theme.mention
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.alignment: Qt.AlignRight
                            text: qsTr("Messages: %1").arg(row.modelData.messages)
                            color: Theme.textSecondary
                            font.pixelSize: Theme.smallFontSize
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.topMargin: 2
            visible: recap.entries.length > recap.shownMax
            text: qsTr("Other conversations: %1").arg(recap.entries.length - recap.shownMax)
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.topMargin: 8
            spacing: 8

            Item { Layout.fillWidth: true }
            AppButton {
                compact: true
                visible: recap.anyMention
                text: qsTr("Mentions")
                onClicked: {
                    recap.mentionsRequested()
                    recap.close()
                }
            }
            AppButton {
                compact: true
                primary: true
                text: qsTr("Close")
                onClicked: recap.close()
            }
        }
    }
}
