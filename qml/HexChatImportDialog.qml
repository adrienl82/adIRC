// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import AdIrc

// adIRC › Import from HexChat…: its networks, with their server, nick,
// channels and commands on connect, its friends, its ignore list and its
// highlighted words. Never a password: the user is told where to enter
// theirs (Client.readHexChat, Client.importHexChat).
Dialog {
    id: dialog

    // Client.readHexChat()
    property var hexchat: ({})
    // The indexes of the networks chosen
    property var chosen: []
    // The networks HexChat lists for everybody, not only those used
    property bool showAll: false
    property bool takeFriends: true
    property bool takeIgnores: true
    property bool takeHighlights: true
    // Client.importHexChat(), once done
    property var report: null

    readonly property var networks: hexchat.networks || []
    readonly property var shown: {
        const used = networks.filter(n => n.used)
        return showAll ? used.concat(networks.filter(n => !n.used)) : used
    }
    readonly property int otherCount: networks.filter(n => !n.used).length
    readonly property int friendCount: (hexchat.friends || []).length
    readonly property int ignoreCount: (hexchat.ignores || []).length
    readonly property int wordCount: (hexchat.highlightWords || []).length
    readonly property int exceptionCount: (hexchat.highlightExceptions || []).length
    readonly property bool anything: chosen.length > 0 || (takeFriends && friendCount > 0)
                                     || (takeIgnores && ignoreCount > 0)
                                     || (takeHighlights && wordCount + exceptionCount > 0)

    // The window of a server: to enter the passwords
    signal serversRequested(IrcSession session)

    function load(folder) {
        hexchat = Client.readHexChat(folder)
        report = null
        showAll = false
        takeFriends = true
        takeIgnores = true
        takeHighlights = true
        const picked = []
        for (const n of networks) {
            if (n.used && !n.existing)
                picked.push(n.index)
        }
        chosen = picked
    }

    function openFor(folder) {
        load(folder)
        open()
    }

    function toggle(index) {
        const list = chosen.slice()
        const at = list.indexOf(index)
        if (at >= 0)
            list.splice(at, 1)
        else
            list.push(index)
        chosen = list
    }

    function submit() {
        report = Client.importHexChat(hexchat.folder, chosen, takeFriends && friendCount > 0,
                                      takeIgnores && ignoreCount > 0, takeHighlights && wordCount + exceptionCount > 0)
    }

    // Server, nick, channels
    function details(n) {
        const parts = [n.host + ":" + n.port + (n.tls ? " · TLS" : "")]
        if (n.nick.length > 0)
            parts.push(n.nick)
        if (n.channels.length > 0 && n.channels.length <= 3)
            parts.push(n.channels.join(", "))
        else if (n.channels.length > 3)
            parts.push(qsTr("%1 and %2 other channels").arg(n.channels.slice(0, 2).join(", ")).arg(n.channels.length - 2))
        if (n.autoConnect)
            parts.push(qsTr("connects at startup"))
        return parts.join(" · ")
    }

    // What the user will have to do, or why it cannot be chosen
    function remarks(n) {
        if (n.existing)
            return qsTr("Already in adIRC")
        const parts = []
        if (n.login === "sasl")
            parts.push(qsTr("SASL password to enter"))
        else if (n.login === "nickserv")
            parts.push(qsTr("NickServ password to enter"))
        else if (n.login === "password")
            parts.push(qsTr("server password to enter"))
        else if (n.login === "external")
            parts.push(qsTr("client certificate to choose"))
        else if (n.login === "other")
            parts.push(qsTr("sign-in command to add"))
        if (n.commandsLeftOut === 1)
            parts.push(qsTr("a command with a password left out"))
        else if (n.commandsLeftOut > 1)
            parts.push(qsTr("%1 commands with a password left out").arg(n.commandsLeftOut))
        if (n.keyedChannelsLeftOut.length > 0)
            parts.push(qsTr("left out, with a key: %1").arg(n.keyedChannelsLeftOut.join(", ")))
        const text = parts.join(" · ")
        return text.charAt(0).toUpperCase() + text.slice(1)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(640, parent.width - 40)
    height: Math.min(680, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("HexChat's folder")
        onAccepted: dialog.load(Client.localPath(selectedFolder))
    }

    header: ColumnLayout {
        spacing: 6

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: qsTr("Import from HexChat")
            color: Theme.text
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            visible: dialog.report === null
            text: qsTr("Its networks with their server, nick, channels and commands on connect, its friends, its "
                       + "ignore list and its highlighted words. Never a password: you enter yours in adIRC.")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 14
            visible: dialog.report === null
            spacing: 10

            Label {
                Layout.fillWidth: true
                text: dialog.hexchat.found ? qsTr("From %1").arg(dialog.hexchat.folder)
                      : (dialog.hexchat.folder || "").length > 0
                        ? qsTr("HexChat's settings are not in %1.").arg(dialog.hexchat.folder)
                        : qsTr("HexChat's settings were not found.")
                color: dialog.hexchat.found ? Theme.textSecondary : Theme.error
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideMiddle
            }
            AppButton {
                compact: true
                text: qsTr("Choose its folder…")
                onClicked: folderDialog.open()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }
    }

    contentItem: StackLayout {
        currentIndex: dialog.report === null ? 0 : 1

        // What to import
        ListView {
            id: list
            clip: true
            model: dialog.shown
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            delegate: ItemDelegate {
                id: row
                required property var modelData
                readonly property bool existing: modelData.existing
                readonly property bool picked: dialog.chosen.indexOf(modelData.index) >= 0

                width: ListView.view.width
                leftPadding: 24
                rightPadding: 20
                topPadding: 9
                bottomPadding: 9
                enabled: !existing
                onClicked: dialog.toggle(modelData.index)

                background: Rectangle { color: row.hovered && !row.existing ? Theme.hover : "transparent" }

                contentItem: RowLayout {
                    spacing: 12

                    Rectangle {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 1
                        implicitWidth: 18
                        implicitHeight: 18
                        radius: 4
                        color: row.picked ? Theme.accent : "transparent"
                        border.color: row.picked ? Theme.accent : Theme.border
                        opacity: row.existing ? 0.4 : 1

                        Label {
                            anchors.centerIn: parent
                            visible: row.picked
                            text: "✓"
                            color: Theme.accentText
                            font.pixelSize: 12
                            font.weight: Font.Bold
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name
                            color: row.existing ? Theme.textMuted : Theme.text
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: dialog.details(row.modelData)
                            color: Theme.textMuted
                            font.pixelSize: Theme.smallFontSize
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: dialog.remarks(row.modelData)
                            color: row.existing ? Theme.textMuted : Theme.mention
                            font.pixelSize: Theme.smallFontSize
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }

            footer: Item {
                width: ListView.view.width
                implicitHeight: dialog.otherCount > 0 ? showButton.implicitHeight + 24 : 0
                visible: dialog.otherCount > 0

                AppButton {
                    id: showButton
                    anchors.left: parent.left
                    anchors.leftMargin: 24
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    text: dialog.showAll ? qsTr("Hide the networks you did not use")
                                         : qsTr("Show the %1 other networks of HexChat's list").arg(dialog.otherCount)
                    onClicked: dialog.showAll = !dialog.showAll
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 48
                visible: list.count === 0 && dialog.hexchat.found === true && dialog.otherCount === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No network in HexChat's list.")
                color: Theme.textMuted
            }
        }

        // What was done, and what is left to the user
        Flickable {
            id: summary
            clip: true
            contentHeight: done.implicitHeight + 40
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            readonly property var imported: dialog.report ? dialog.report.networks : []

            ColumnLayout {
                id: done
                x: 24
                y: 20
                width: summary.width - 48
                spacing: 6

                component Line: Label {
                    Layout.fillWidth: true
                    color: Theme.text
                    wrapMode: Text.Wrap
                }

                Line {
                    text: summary.imported.length === 0 ? qsTr("No network imported.")
                          : dialog.report.channels === 1
                            ? qsTr("Networks: %1, with 1 channel to join.")
                                  .arg(summary.imported.map(n => n.name).join(", "))
                            : qsTr("Networks: %1, with %2 channels to join.")
                                  .arg(summary.imported.map(n => n.name).join(", ")).arg(dialog.report.channels)
                }
                Line {
                    visible: dialog.report !== null && dialog.report.friends > 0
                    text: dialog.report ? qsTr("Friends added: %1.").arg(dialog.report.friends) : ""
                }
                Line {
                    visible: dialog.report !== null && dialog.report.ignores > 0
                    text: dialog.report ? qsTr("Ignored people: %1, on every network.").arg(dialog.report.ignores) : ""
                }
                Line {
                    visible: dialog.report !== null && dialog.report.highlightWords + dialog.report.highlightExceptions > 0
                    text: dialog.report ? qsTr("Highlighted words added: %1; nicks that never highlight: %2.")
                                          .arg(dialog.report.highlightWords).arg(dialog.report.highlightExceptions)
                                        : ""
                }

                Repeater {
                    model: summary.imported.filter(n => n.notes.length > 0)

                    ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.topMargin: 10
                        spacing: 4

                        Label {
                            Layout.fillWidth: true
                            text: parent.modelData.name
                            color: Theme.text
                            font.weight: Font.DemiBold
                        }
                        Repeater {
                            model: parent.modelData.notes
                            Label {
                                required property string modelData
                                Layout.fillWidth: true
                                text: "• " + modelData
                                color: Theme.mention
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    visible: dialog.report !== null && dialog.report.leftOut.length > 0
                    text: qsTr("Left out")
                    color: Theme.text
                    font.weight: Font.DemiBold
                }
                Repeater {
                    model: dialog.report ? dialog.report.leftOut : []
                    Label {
                        required property string modelData
                        Layout.fillWidth: true
                        text: "• " + modelData
                        color: Theme.textSecondary
                        wrapMode: Text.Wrap
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    visible: summary.imported.length > 0
                    text: qsTr("The networks are not connected yet. Those HexChat connected to at startup connect when "
                               + "adIRC starts; the others, from their menu.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    footer: Item {
        implicitHeight: footerColumn.implicitHeight + 32

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        ColumnLayout {
            id: footerColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 24
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            // Also
            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.report === null && dialog.hexchat.found === true
                         && dialog.friendCount + dialog.ignoreCount + dialog.wordCount + dialog.exceptionCount > 0
                spacing: 2

                AppSwitch {
                    readonly property var friends: dialog.hexchat.friends || []
                    Layout.fillWidth: true
                    visible: dialog.friendCount > 0
                    text: qsTr("Friends (%1): %2").arg(friends.length)
                          .arg(friends.slice(0, 4).join(", ") + (friends.length > 4 ? ", …" : ""))
                    checked: dialog.takeFriends
                    onToggled: dialog.takeFriends = checked
                }
                AppSwitch {
                    Layout.fillWidth: true
                    visible: dialog.ignoreCount > 0
                    text: qsTr("Ignored people (%1), on every network").arg(dialog.ignoreCount)
                    checked: dialog.takeIgnores
                    onToggled: dialog.takeIgnores = checked
                }
                AppSwitch {
                    Layout.fillWidth: true
                    visible: dialog.wordCount + dialog.exceptionCount > 0
                    text: qsTr("Highlighted words (%1) and nicks that never highlight (%2)")
                          .arg(dialog.wordCount).arg(dialog.exceptionCount)
                    checked: dialog.takeHighlights
                    onToggled: dialog.takeHighlights = checked
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Item { Layout.fillWidth: true }
                // Choosing
                AppButton {
                    visible: dialog.report === null
                    text: qsTr("Cancel")
                    onClicked: dialog.close()
                }
                AppButton {
                    visible: dialog.report === null
                    primary: true
                    enabled: dialog.hexchat.found === true && dialog.anything
                    text: qsTr("Import")
                    onClicked: dialog.submit()
                }
                // Done
                AppButton {
                    readonly property var first: summary.imported.find(n => n.notes.length > 0)
                    visible: dialog.report !== null && first !== undefined
                    text: qsTr("Servers and channels…")
                    onClicked: {
                        const session = first.session
                        dialog.close()
                        dialog.serversRequested(session)
                    }
                }
                AppButton {
                    readonly property var starting: summary.imported.filter(n => n.autoConnect)
                    visible: dialog.report !== null && starting.length > 0
                    text: qsTr("Connect now")
                    onClicked: {
                        for (const n of starting)
                            Client.connectServer(n.session)
                        dialog.close()
                    }
                }
                AppButton {
                    visible: dialog.report !== null
                    primary: true
                    text: qsTr("Close")
                    onClicked: dialog.close()
                }
            }
        }
    }
}
