// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The preferences of the interface, the notifications and the logs. They
// apply at once.
Dialog {
    id: dialog

    // Whether the system has a notification area
    property bool trayAvailable: true
    property int page: 0

    readonly property QtObject view: AppSettings.view
    readonly property QtObject behavior: AppSettings.window
    readonly property QtObject notifier: Client.notifier
    readonly property var pages: [qsTr("Window"), qsTr("Messages"), qsTr("Notifications"), qsTr("Logs")]

    // Servers and channels, where the ignore lists are
    signal serversRequested()

    function timeSample(format) {
        return Qt.formatTime(new Date(), format)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(800, parent.width - 40)
    height: Math.min(620, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    Overlay.modal: Rectangle { color: "#a0000000" }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Preferences")
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        padding: 24
        bottomPadding: 12
    }

    // The ids of this file are not seen from the inline components
    component Heading: Label {
        Layout.topMargin: 10
        color: Theme.text
        font.weight: Font.DemiBold
    }

    component Hint: Label {
        Layout.fillWidth: true
        color: Theme.textMuted
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.Wrap
    }

    // A switch for target[setting]
    component SettingSwitch: AppSwitch {
        id: settingSwitch
        required property QtObject target
        required property string setting
        checked: target[setting]
        onToggled: {
            target[setting] = checked
            checked = Qt.binding(() => settingSwitch.target[settingSwitch.setting])
        }
    }

    // One of the values of target[setting]
    component SettingChoice: RadioButton {
        id: choice
        required property QtObject target
        required property string setting
        required property var value
        autoExclusive: false
        checked: target[setting] === value
        leftPadding: 0
        onClicked: {
            target[setting] = value
            checked = Qt.binding(() => choice.target[choice.setting] === choice.value)
        }
        indicator: Rectangle {
            x: choice.leftPadding
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 18
            implicitHeight: 18
            radius: 9
            color: "transparent"
            border.width: 2
            border.color: choice.checked ? Theme.accent : Theme.border

            Rectangle {
                anchors.centerIn: parent
                width: 8
                height: 8
                radius: 4
                color: Theme.accent
                visible: choice.checked
            }
        }
        contentItem: Label {
            text: choice.text
            color: choice.enabled ? Theme.text : Theme.textMuted
            leftPadding: choice.indicator.width + 10
            verticalAlignment: Text.AlignVCenter
        }
    }

    // A page that scrolls when it is taller than the dialog
    component Page: ScrollView {
        id: page
        default property alias content: column.data
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            id: column
            x: 24
            width: page.availableWidth - 48
            spacing: 10

            Item { Layout.preferredHeight: 2 }
        }
    }

    contentItem: RowLayout {
        spacing: 0

        // The pages
        ListView {
            id: pageList
            Layout.preferredWidth: 190
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            model: dialog.pages
            spacing: 2
            interactive: false

            delegate: ItemDelegate {
                id: entry
                required property string modelData
                required property int index

                width: ListView.view.width
                height: 38
                leftPadding: 14
                onClicked: dialog.page = index

                background: Rectangle {
                    radius: 8
                    color: dialog.page === entry.index ? Theme.selection : entry.hovered ? Theme.hover : "transparent"
                }
                contentItem: Label {
                    text: entry.modelData
                    color: dialog.page === entry.index ? Theme.text : Theme.textSecondary
                    font.weight: dialog.page === entry.index ? Font.DemiBold : Font.Normal
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 1
            color: Theme.border
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: dialog.page

            // Window
            Page {
                Heading { text: qsTr("Closing the window") }
                SettingSwitch {
                    text: Qt.platform.os === "osx" ? qsTr("Keep running when the window is closed")
                                                   : qsTr("Close to the notification area")
                    enabled: dialog.trayAvailable
                    target: dialog.behavior
                    setting: "closeToTray"
                }
                Hint {
                    text: !dialog.trayAvailable
                          ? qsTr("This system has no notification area: the close button quits adIRC.")
                          : Qt.platform.os === "osx"
                            ? qsTr("adIRC stays connected: click its icon in the Dock or in the menu bar to bring the window back.")
                            : qsTr("adIRC stays connected, with its icon in the notification area: click it to bring the "
                                   + "window back, right-click it to quit. adIRC › Quit (Ctrl+Q) quits too.")
                }

                Heading { text: qsTr("Channels and conversations") }
                SettingChoice {
                    text: qsTr("In a list on the left")
                    target: dialog.view
                    setting: "bufferList"
                    value: "sidebar"
                }
                SettingChoice {
                    text: qsTr("In tabs at the bottom")
                    target: dialog.view
                    setting: "bufferList"
                    value: "tabs"
                }
                SettingSwitch {
                    text: qsTr("Show the members of the channel")
                    target: dialog.view
                    setting: "showNickList"
                }
            }

            // Messages
            Page {
                Heading { text: qsTr("Text") }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("Size")
                        color: Theme.text
                        Layout.preferredWidth: 90
                    }
                    AppButton {
                        compact: true
                        text: "−"
                        enabled: dialog.view.fontSize > AppSettings.minFontSize
                        onClicked: dialog.view.fontSize = dialog.view.fontSize - 1
                    }
                    Label {
                        text: dialog.view.fontSize
                        color: Theme.text
                        horizontalAlignment: Text.AlignHCenter
                        Layout.preferredWidth: 28
                    }
                    AppButton {
                        compact: true
                        text: "+"
                        enabled: dialog.view.fontSize < AppSettings.maxFontSize
                        onClicked: dialog.view.fontSize = dialog.view.fontSize + 1
                    }
                    AppButton {
                        compact: true
                        visible: dialog.view.fontSize !== 14
                        text: qsTr("Reset")
                        onClicked: dialog.view.fontSize = 14
                    }
                }
                SettingSwitch {
                    text: qsTr("Monospace font")
                    target: dialog.view
                    setting: "monospace"
                }
                SettingSwitch {
                    text: qsTr("Colored nicknames")
                    target: dialog.view
                    setting: "nickColors"
                }

                Heading { text: qsTr("Time of the messages") }
                SettingChoice {
                    text: qsTr("24-hour (%1)").arg(dialog.timeSample("HH:mm"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "HH:mm"
                }
                SettingChoice {
                    text: qsTr("24-hour with seconds (%1)").arg(dialog.timeSample("HH:mm:ss"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "HH:mm:ss"
                }
                SettingChoice {
                    text: qsTr("12-hour (%1)").arg(dialog.timeSample("h:mm AP"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "h:mm AP"
                }
                SettingChoice {
                    text: qsTr("None")
                    target: dialog.view
                    setting: "timeFormat"
                    value: ""
                }

                // What the messages look like now
                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    implicitHeight: preview.implicitHeight + 20
                    radius: 8
                    color: Theme.bg
                    border.color: Theme.border

                    Column {
                        id: preview
                        x: 14
                        y: 10
                        width: parent.width - 28
                        spacing: 6

                        Repeater {
                            model: [
                                { nick: "alice", color: "#56b6c2", text: qsTr("Hello everyone!") },
                                { nick: "bob", color: "#e5c07b", text: qsTr("Has anyone tried the new client?") }
                            ]
                            delegate: Row {
                                id: previewLine
                                required property var modelData
                                readonly property string family: dialog.view.monospace ? Theme.monoFamily
                                                                                       : Qt.application.font.family
                                spacing: 12

                                Text {
                                    visible: dialog.view.timeFormat.length > 0
                                    anchors.baseline: previewText.baseline
                                    text: dialog.timeSample(dialog.view.timeFormat)
                                    color: Theme.textMuted
                                    font.family: Theme.monoFamily
                                    font.pixelSize: dialog.view.fontSize - 2
                                }
                                Text {
                                    anchors.baseline: previewText.baseline
                                    text: previewLine.modelData.nick
                                    color: AppSettings.nickColor(previewLine.modelData.color)
                                    font.family: previewLine.family
                                    font.pixelSize: dialog.view.fontSize
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    id: previewText
                                    text: previewLine.modelData.text
                                    color: Theme.text
                                    font.family: previewLine.family
                                    font.pixelSize: dialog.view.fontSize
                                }
                            }
                        }
                    }
                }

                Heading { text: qsTr("Joins and departures") }
                SettingChoice {
                    text: qsTr("All of them")
                    target: dialog.view
                    setting: "events"
                    value: "all"
                }
                SettingChoice {
                    text: qsTr("Of people who spoke in the last 10 minutes")
                    target: dialog.view
                    setting: "events"
                    value: "active"
                }
                SettingChoice {
                    text: qsTr("None")
                    target: dialog.view
                    setting: "events"
                    value: "none"
                }
                Hint { text: qsTr("Arrivals, departures, disconnections and nick changes. Yours are always shown, and the history follows the same choice.") }

                Heading { text: qsTr("Ignored people") }
                Hint {
                    text: qsTr("Each network has its own list: /ignore nick, Ignore in a member's menu, or the Ignored "
                               + "section of Servers and channels.")
                }
                AppButton {
                    compact: true
                    text: qsTr("Servers and channels…")
                    onClicked: {
                        dialog.close()
                        dialog.serversRequested()
                    }
                }
                Item { Layout.preferredHeight: 8 }
            }

            // Notifications
            Page {
                Heading { text: qsTr("Notify me") }
                SettingSwitch {
                    text: qsTr("When my nick is mentioned")
                    target: dialog.notifier
                    setting: "mentions"
                }
                SettingSwitch {
                    text: qsTr("Of private messages")
                    target: dialog.notifier
                    setting: "privateMessages"
                }
                Hint { text: qsTr("Only in the conversations you are not looking at.") }

                Heading { text: qsTr("How") }
                SettingSwitch {
                    text: qsTr("Show a notification")
                    target: dialog.notifier
                    setting: "popups"
                }
                SettingSwitch {
                    text: qsTr("Play a sound")
                    target: dialog.notifier
                    setting: "sound"
                }
                SettingSwitch {
                    text: Qt.platform.os === "osx" ? qsTr("Bounce the Dock icon") : qsTr("Flash the taskbar button")
                    target: dialog.notifier
                    setting: "flash"
                }
                Hint { text: qsTr("While adIRC is in front (another conversation is shown), only the sound plays.") }
                AppButton {
                    compact: true
                    text: qsTr("Try them")
                    onClicked: dialog.notifier.preview()
                }
                Hint {
                    visible: Qt.platform.os === "windows"
                    text: qsTr("Windows plays its own sound with each notification: change it or turn it off in "
                               + "Settings › System › Notifications › adIRC. The sound of adIRC is the “Instant Message "
                               + "Notification” of the Windows sound scheme.")
                }
                Hint {
                    visible: Qt.platform.os === "linux"
                    text: qsTr("The notifications go through the icon in the notification area (StatusNotifierItem): "
                               + "on GNOME, the AppIndicator extension is needed.")
                }
            }

            // Logs
            Page {
                Heading { text: qsTr("Logs") }
                AppSwitch {
                    id: loggingSwitch
                    text: qsTr("Keep a log of the conversations")
                    checked: Client.loggingEnabled
                    onToggled: {
                        Client.loggingEnabled = checked
                        checked = Qt.binding(() => Client.loggingEnabled)
                    }
                }
                Hint {
                    visible: Client.loggingEnabled !== (Client.logPath.length > 0)
                    color: Theme.mention
                    text: qsTr("Applied the next time adIRC starts.")
                }
                Hint {
                    text: qsTr("Each channel shows its last 200 lines when adIRC starts, and Ctrl+F and Ctrl+Shift+F "
                               + "search the logs. Not logged: information messages, the server's notices, the commands "
                               + "sent at connection, and identification messages.")
                }

                Heading { text: qsTr("Profile folder") }
                TextEdit {
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    text: Client.profilePath
                    color: Theme.text
                    selectionColor: Theme.accent
                    selectedTextColor: Theme.accentText
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize + 1
                }
                AppButton {
                    compact: true
                    text: qsTr("Open the folder")
                    onClicked: Client.openProfileFolder()
                }
                Hint {
                    text: qsTr("The settings (adIRC.ini) and the logs (logs.sqlite). adIRC --profile <folder> uses "
                               + "another folder; adIRC --import-hexchat adds HexChat's logs.")
                }
            }
        }
    }

    footer: Item {
        implicitHeight: closeButton.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        AppButton {
            id: closeButton
            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            primary: true
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }
}
