// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import AdIrc

// adIRC › Import from another client…: the settings of HexChat or mIRC,
// their networks with their server, nick, channels and commands on
// connect, the friends, the ignore list and the highlighted words. Never a
// password: the user is told where to enter theirs
// (Client.readClientConfig, Client.importClientConfig).
Dialog {
    id: dialog

    // The client chosen ("hexchat", "mirc", "kvirc", "irssi", "weechat", "konversation",
    // "xchat") and Client.readClientConfig()
    property string client: ""
    property var config: ({})
    // The indexes of the networks chosen
    property var chosen: []
    // The networks the client lists for everybody, not only those used
    property bool showAll: false
    property bool takeFriends: true
    property bool takeIgnores: true
    property bool takeHighlights: true
    // Client.importClientConfig(), once done
    property var report: null

    readonly property string clientName: config.clientName || ""
    readonly property int clientIndex: Client.importClients.findIndex(c => c.id === client)
    readonly property var networks: config.networks || []
    readonly property var shown: {
        const used = networks.filter(n => n.used)
        return showAll ? used.concat(networks.filter(n => !n.used)) : used
    }
    readonly property int otherCount: networks.filter(n => !n.used).length
    readonly property int friendCount: (config.friends || []).length
    readonly property int ignoreCount: (config.ignores || []).length
    readonly property int wordCount: (config.highlightWords || []).length
    readonly property int exceptionCount: (config.highlightExceptions || []).length
    readonly property bool anything: chosen.length > 0 || (takeFriends && friendCount > 0)
                                     || (takeIgnores && ignoreCount > 0)
                                     || (takeHighlights && wordCount + exceptionCount > 0)

    // The window of a server: to enter the passwords
    signal serversRequested(IrcSession session)

    function load(id, folder) {
        client = id
        config = Client.readClientConfig(id, folder)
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

    // "": the first found on this system
    function openFor(id) {
        const clients = Client.importClients
        load(id.length > 0 || clients.length === 0 ? id : clients[0].id, "")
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
        report = Client.importClientConfig(client, config.folder, chosen, takeFriends && friendCount > 0,
                                           takeIgnores && ignoreCount > 0,
                                           takeHighlights && wordCount + exceptionCount > 0)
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
        if (n.encoding)
            parts.push(n.encoding)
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
        else if (n.login === "unknown")
            parts.push(qsTr("password to enter"))
        if (n.commandsLeftOut === 1)
            parts.push(qsTr("a command with a password left out"))
        else if (n.commandsLeftOut > 1)
            parts.push(qsTr("%1 commands with a password left out").arg(n.commandsLeftOut))
        if (n.scriptedCommandsLeftOut === 1)
            parts.push(qsTr("a command with identifiers left out"))
        else if (n.scriptedCommandsLeftOut > 1)
            parts.push(qsTr("%1 commands with identifiers left out").arg(n.scriptedCommandsLeftOut))
        if (n.channelCommandsLeftOut === 1)
            parts.push(qsTr("a command on joining a channel left out"))
        else if (n.channelCommandsLeftOut > 1)
            parts.push(qsTr("%1 commands on joining a channel left out").arg(n.channelCommandsLeftOut))
        if (n.keyedChannelsLeftOut.length > 0)
            parts.push(qsTr("left out, with a key: %1").arg(n.keyedChannelsLeftOut.join(", ")))
        if (n.encodingLeftOut)
            parts.push(qsTr("%1 not available: UTF-8 instead").arg(n.encodingLeftOut))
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
        title: qsTr("%1's folder").arg(dialog.clientName)
        onAccepted: dialog.load(dialog.client, Client.localPath(selectedFolder))
    }

    header: ColumnLayout {
        spacing: 6

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: qsTr("Import from another client")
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

            ComboBox {
                id: clientBox
                objectName: "importClient"
                // As wide as the longest name
                implicitContentWidthPolicy: ComboBox.WidestText
                Layout.preferredWidth: implicitWidth
                model: Client.importClients
                textRole: "name"
                currentIndex: Math.max(0, dialog.clientIndex)
                onActivated: index => dialog.load(Client.importClients[index].id, "")
            }
            Label {
                Layout.fillWidth: true
                text: dialog.config.found ? qsTr("From %1").arg(dialog.config.folder)
                      : (dialog.config.folder || "").length > 0
                        ? qsTr("The settings of %1 are not in %2.").arg(dialog.clientName).arg(dialog.config.folder)
                        : qsTr("The settings of %1 were not found on this computer.").arg(dialog.clientName)
                color: dialog.config.found ? Theme.textSecondary : Theme.error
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
                          : dialog.otherCount === 1 ? qsTr("Show the other network of %1's list").arg(dialog.clientName)
                          : qsTr("Show the %1 other networks of %2's list").arg(dialog.otherCount)
                                .arg(dialog.clientName)
                    onClicked: dialog.showAll = !dialog.showAll
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 48
                visible: list.count === 0 && dialog.config.found === true && dialog.otherCount === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No network in %1's list.").arg(dialog.clientName)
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
                    visible: dialog.report !== null && dialog.report.aliases > 0
                    text: dialog.report ? qsTr("Personal commands added: %1 (Preferences › Scripts).").arg(dialog.report.aliases) : ""
                }
                Line {
                    visible: dialog.report !== null && dialog.report.ignores > 0
                    text: dialog.report ? qsTr("Ignored people: %1, on every network.").arg(dialog.report.ignores) : ""
                }
                Line {
                    visible: dialog.report !== null && dialog.report.highlightWords + dialog.report.highlightExceptions > 0
                    text: !dialog.report ? ""
                          : dialog.report.highlightExceptions > 0
                            ? qsTr("Highlighted words added: %1; nicks that never highlight: %2.")
                                  .arg(dialog.report.highlightWords).arg(dialog.report.highlightExceptions)
                            : qsTr("Highlighted words added: %1.").arg(dialog.report.highlightWords)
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
                    text: summary.imported.some(n => n.autoConnect)
                          ? qsTr("The networks are not connected yet. Those %1 connected to at startup connect when "
                                 + "adIRC starts; the others, from their menu.").arg(dialog.clientName)
                          : qsTr("The networks are not connected yet: connect to them from their menu.")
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
                visible: dialog.report === null && dialog.config.found === true
                         && dialog.friendCount + dialog.ignoreCount + dialog.wordCount + dialog.exceptionCount > 0
                spacing: 2

                AppSwitch {
                    readonly property var friends: dialog.config.friends || []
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
                    text: dialog.exceptionCount > 0
                          ? qsTr("Highlighted words (%1) and nicks that never highlight (%2)")
                                .arg(dialog.wordCount).arg(dialog.exceptionCount)
                          : qsTr("Highlighted words (%1)").arg(dialog.wordCount)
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
                    enabled: dialog.config.found === true && dialog.anything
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
