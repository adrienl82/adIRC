// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// A conversation in a window of its own (its menu, Open in a new window):
// its messages and its input, side by side with the main window, which
// still lists it. Its messages count as read while it is in front.
ApplicationWindow {
    id: conversationWindow

    property Buffer buffer: null
    // From the main window: what it shows of the arrivals and departures,
    // the width of the nicks, and where to ask before deleting a message
    property int events: MessageFilter.AllEvents
    property int nickColumn: 150
    signal redactRequested(var buffer, string msgid, string sender, bool own)

    width: 720
    height: 560
    minimumWidth: 420
    minimumHeight: 300
    visible: true
    color: Theme.bg
    title: buffer ? (buffer.session ? buffer.name + " — " + buffer.session.name : buffer.name) + " — adIRC" : "adIRC"

    // Its messages read as they come, while it is the window in front
    function readIfActive() {
        if (active && buffer)
            Client.readApart(buffer)
    }
    onActiveChanged: readIfActive()
    Connections {
        target: conversationWindow.buffer ? conversationWindow.buffer.messages : null
        function onRowsInserted() { readTimer.restart() }
    }
    Timer {
        id: readTimer
        interval: 1000
        onTriggered: conversationWindow.readIfActive()
    }

    Component.onCompleted: {
        if (buffer)
            Client.showApart(buffer, true)
        inputBar.focusInput()
    }
    onClosing: {
        if (buffer)
            Client.showApart(buffer, false)
        destroy()
    }
    // Closed, or the conversation gone: the window too
    onBufferChanged: if (!buffer) close()

    Shortcut {
        sequence: "Ctrl+W"
        onActivated: conversationWindow.close()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The conversation and its topic
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: header.implicitHeight + 24
            color: Theme.panel

            ColumnLayout {
                id: header
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    text: conversationWindow.buffer ? conversationWindow.buffer.name : ""
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: conversationWindow.buffer ? conversationWindow.buffer.topicText : ""
                    textFormat: Text.PlainText
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideRight
                }
            }
        }

        MessageView {
            id: messageView
            Layout.fillWidth: true
            Layout.fillHeight: true
            buffer: conversationWindow.buffer
            events: conversationWindow.events
            nickColumn: conversationWindow.nickColumn
            onReplyRequested: inputBar.focusInput()
            onInputRequested: inputBar.focusInput()
            onRedactRequested: (buffer, msgid, sender, own) => conversationWindow.redactRequested(buffer, msgid, sender, own)
        }

        InputBar {
            id: inputBar
            Layout.fillWidth: true
            buffer: conversationWindow.buffer
        }
    }
}
