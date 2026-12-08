// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// Who someone is: what the server answers to /whois (Who is it? in the menu of
// a nick), IrcSession::whoisReceived
Dialog {
    id: dialog

    property IrcSession session: null
    // WhoisReply::toMap(), with channels as {name, prefix, joined}, the
    // color of the nick, and self
    property var whois: ({})
    // Refresh: until the answer comes
    property bool waiting: false
    property bool isFriend: false

    readonly property string nick: whois.nick || ""
    readonly property bool found: whois.found !== false
    readonly property bool self: !!whois.self
    readonly property bool online: session !== null && session.connected
    readonly property string network: session ? session.name : ""

    function show(target, answer) {
        session = target
        whois = answer
        waiting = false
        isFriend = Client.isFriend(nick)
        if (!visible)
            open()
    }

    function refresh() {
        if (!online)
            return
        waiting = true
        waitTimer.restart()
        session.whois(nick)
    }

    function talk() {
        Client.openQueryOn(session, nick)
        close()
    }

    // The channel, or join it
    function goTo(channel) {
        Client.runCommand(session.serverBuffer, "/join " + channel)
        close()
    }

    function count(n, one, many) {
        return (n === 1 ? one : many).arg(n)
    }

    function escapeHtml(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    // The two largest units: "2 days, 3 hours"
    function duration(seconds) {
        if (seconds < 60)
            return count(seconds, qsTr("%1 second"), qsTr("%1 seconds"))
        const units = [[86400, qsTr("%1 day"), qsTr("%1 days")],
                       [3600, qsTr("%1 hour"), qsTr("%1 hours")],
                       [60, qsTr("%1 minute"), qsTr("%1 minutes")]]
        const parts = []
        let rest = seconds
        for (let i = 0; i < units.length && parts.length < 2; ++i) {
            const n = Math.floor(rest / units[i][0])
            rest -= n * units[i][0]
            if (n > 0)
                parts.push(count(n, units[i][1], units[i][2]))
            else if (parts.length > 0)
                break // "2 days", not "2 days, 5 minutes"
        }
        return parts.join(", ")
    }

    function since(signon) {
        const ago = Math.max(0, Math.floor(Date.now() / 1000) - signon)
        return qsTr("%1 (%2 ago)").arg(new Date(signon * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat))
                                  .arg(duration(ago))
    }

    function status() {
        if (!found)
            return qsTr("Not on %1 now").arg(network)
        if (whois.away)
            return qsTr("Away: %1").arg(whois.away)
        return qsTr("Online on %1").arg(network)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(540, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    Timer {
        id: waitTimer
        interval: 10000
        onTriggered: dialog.waiting = false
    }

    Connections {
        target: Client
        enabled: dialog.visible
        function onFriendsChanged() { dialog.isFriend = Client.isFriend(dialog.nick) }
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    component Badge: Label {
        Layout.alignment: Qt.AlignVCenter
        leftPadding: 8
        rightPadding: 8
        topPadding: 2
        bottomPadding: 2
        color: Theme.textSecondary
        font.pixelSize: Theme.smallFontSize - 1
        font.weight: Font.DemiBold
        background: Rectangle {
            radius: height / 2
            color: Theme.surface
            border.color: Theme.border
        }
    }

    component Field: Label {
        Layout.alignment: Qt.AlignTop
        color: Theme.textSecondary
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.DemiBold
        topPadding: 2
    }

    // Selectable, to be copied
    component Value: TextEdit {
        Layout.fillWidth: true
        Accessible.role: Accessible.StaticText
        Accessible.name: text
        readOnly: true
        selectByMouse: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.Wrap
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentText
        font.pixelSize: Theme.fontSize
    }

    header: ColumnLayout {
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            spacing: 8

            Label {
                id: nickLabel
                Layout.maximumWidth: parent.width - 150
                text: dialog.nick
                color: dialog.whois.color ? AppSettings.nickColor(dialog.whois.color) : Theme.text
                textFormat: Text.PlainText
                font.pixelSize: 18
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Badge {
                visible: dialog.self
                text: qsTr("You")
            }
            Badge {
                visible: !!dialog.whois.bot
                text: qsTr("Bot")
            }
            Badge {
                visible: dialog.isFriend && !dialog.self
                text: qsTr("Friend")
            }
            Item { Layout.fillWidth: true }
        }
        Value {
            visible: text.length > 0
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: dialog.whois.realName || ""
            color: Theme.textSecondary
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 2
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 16
            spacing: 8

            // Online, away, or not there: a full dot, an amber one, an empty one
            Rectangle {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 4
                Layout.preferredWidth: 10
                Layout.preferredHeight: 10
                radius: 5
                color: !dialog.found ? "transparent" : dialog.whois.away ? Theme.mention : Theme.online
                border.width: dialog.found ? 0 : 1.5
                border.color: Theme.offline
            }
            Label {
                Layout.fillWidth: true
                text: dialog.status()
                color: !dialog.found ? Theme.textMuted : dialog.whois.away ? Theme.mention : Theme.online
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }
    }

    contentItem: ScrollView {
        id: scroll
        implicitHeight: content.implicitHeight + 40
        contentWidth: availableWidth
        contentHeight: content.implicitHeight + 40
        clip: true

        ColumnLayout {
            id: content
            x: 24
            y: 20
            width: scroll.availableWidth - 48
            spacing: 0

            // Nobody by that name
            Label {
                visible: !dialog.found
                Layout.fillWidth: true
                text: dialog.isFriend
                      ? qsTr("Nobody uses this nick on %1 now. adIRC tells you when your friends come online.")
                            .arg(dialog.network)
                      : qsTr("Nobody uses this nick on %1 now. Add them to your friends to know when they come "
                             + "online.").arg(dialog.network)
                color: Theme.textSecondary
                wrapMode: Text.Wrap
            }

            GridLayout {
                visible: dialog.found
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 18
                rowSpacing: 10

                Field {
                    visible: address.visible
                    text: qsTr("Address")
                }
                Value {
                    id: address
                    visible: !!dialog.whois.host
                    text: (dialog.whois.user || "") + "@" + (dialog.whois.host || "")
                }

                Field {
                    visible: actualHost.visible
                    text: qsTr("Real address")
                }
                Value {
                    id: actualHost
                    visible: text.length > 0
                    text: dialog.whois.actualHost || ""
                }

                Field {
                    visible: account.visible
                    text: qsTr("Account")
                }
                Value {
                    id: account
                    visible: text.length > 0
                    text: dialog.whois.account || (dialog.whois.registered ? qsTr("Registered nick") : "")
                }

                Field {
                    visible: channels.visible
                    text: qsTr("Channels")
                }
                Flow {
                    id: channels
                    visible: channelRepeater.count > 0
                    Layout.fillWidth: true
                    spacing: 6

                    Repeater {
                        id: channelRepeater
                        model: dialog.whois.channels || []

                        AbstractButton {
                            id: chip
                            required property var modelData

                            hoverEnabled: true
                            leftPadding: 10
                            rightPadding: 10
                            topPadding: 3
                            bottomPadding: 3
                            ToolTip.visible: hovered
                            ToolTip.delay: 500
                            ToolTip.text: modelData.joined ? qsTr("Go to %1").arg(modelData.name)
                                                           : qsTr("Join %1").arg(modelData.name)
                            Accessible.name: ToolTip.text
                            onClicked: dialog.goTo(modelData.name)

                            background: Rectangle {
                                radius: height / 2
                                color: chip.hovered ? Theme.hover : Theme.surface
                                border.color: chip.modelData.joined ? Theme.accent : Theme.border
                            }
                            contentItem: Label {
                                textFormat: Text.StyledText
                                text: (chip.modelData.prefix.length > 0
                                       ? "<span style=\"color:" + Theme.textMuted + "\">"
                                         + dialog.escapeHtml(chip.modelData.prefix) + "</span>" : "")
                                      + dialog.escapeHtml(chip.modelData.name)
                                color: chip.modelData.joined ? Theme.text : Theme.textSecondary
                                font.pixelSize: Theme.smallFontSize + 1
                            }
                        }
                    }
                }

                Field {
                    visible: server.visible
                    text: qsTr("Server")
                }
                Value {
                    id: server
                    visible: !!dialog.whois.server
                    text: (dialog.whois.server || "") + (dialog.whois.serverInfo ? " · " + dialog.whois.serverInfo : "")
                }

                Field {
                    visible: idle.visible
                    text: qsTr("Idle")
                }
                Value {
                    id: idle
                    visible: dialog.whois.idle !== undefined && dialog.whois.idle >= 0
                    text: visible ? dialog.duration(dialog.whois.idle) : ""
                }

                Field {
                    visible: signon.visible
                    text: qsTr("Connected since")
                }
                Value {
                    id: signon
                    visible: dialog.whois.signon > 0
                    text: visible ? dialog.since(dialog.whois.signon) : ""
                }

                Field {
                    visible: secure.visible
                    text: qsTr("Connection")
                }
                Value {
                    id: secure
                    visible: !!dialog.whois.secure
                    text: qsTr("Secure (TLS)")
                }

                Field {
                    visible: fingerprint.visible
                    text: qsTr("Certificate")
                }
                Value {
                    id: fingerprint
                    visible: text.length > 0
                    text: dialog.whois.fingerprint || ""
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize + 1
                    wrapMode: TextEdit.WrapAnywhere
                }

                Field {
                    visible: operatorText.visible
                    text: qsTr("Operator")
                }
                Value {
                    id: operatorText
                    visible: text.length > 0
                    text: dialog.whois.operatorText || ""
                }

                Field {
                    visible: modes.visible
                    text: qsTr("Modes")
                }
                Value {
                    id: modes
                    visible: text.length > 0
                    text: dialog.whois.modes || ""
                }

                Field {
                    visible: other.visible
                    text: qsTr("More")
                }
                Value {
                    id: other
                    visible: text.length > 0
                    text: (dialog.whois.other || []).join("\n")
                }
            }
        }
    }

    footer: Item {
        implicitHeight: buttons.implicitHeight + 36

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        RowLayout {
            id: buttons

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 24
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            AppButton {
                compact: true
                visible: !dialog.self
                text: dialog.isFriend ? qsTr("Remove from friends") : qsTr("Add to friends")
                onClicked: {
                    if (dialog.isFriend)
                        Client.removeFriend(dialog.nick)
                    else
                        Client.addFriend(dialog.nick)
                }
            }
            Item { Layout.fillWidth: true }
            AppButton {
                compact: true
                enabled: dialog.online && !dialog.waiting
                text: dialog.waiting ? qsTr("Refreshing…") : qsTr("Refresh")
                onClicked: dialog.refresh()
            }
            AppButton {
                compact: true
                text: qsTr("Close")
                onClicked: dialog.close()
            }
            AppButton {
                compact: true
                primary: true
                visible: !dialog.self
                enabled: dialog.found && dialog.online
                text: qsTr("Message")
                onClicked: dialog.talk()
            }
        }
    }
}
