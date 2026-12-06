// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Rectangle {
    id: root

    property Buffer buffer
    // Which arrivals and departures are shown (MessageFilter.Events)
    property int events: MessageFilter.AllEvents
    // Width of the nick column: the line between the nicks and the text
    // moves it
    property int nickColumn: 150
    signal addServerRequested()
    signal nickColumnResized(int width)

    // The look of the messages (AppSettings.view)
    readonly property int fontSize: AppSettings.view.fontSize
    readonly property string fontFamily: AppSettings.view.monospace ? Theme.monoFamily : Qt.application.font.family
    readonly property string timeFormat: AppSettings.view.timeFormat
    // Where the nicks start: after the time, as wide as it can be
    readonly property int nickX: timeFormat.length > 0 ? 16 + Math.ceil(timeMetrics.advanceWidth) + 13 : 16
    // A Preview button on the messages with links
    readonly property bool previewsOffered: AppSettings.view.linkPreviews

    color: Theme.bg

    TextMetrics {
        id: timeMetrics
        font.family: Theme.monoFamily
        font.pixelSize: root.fontSize - 2
        text: Qt.formatTime(new Date(2000, 0, 1, 23, 59, 59), root.timeFormat)
    }

    onBufferChanged: Qt.callLater(list.scrollToEnd)

    MessageFilter {
        id: shown
        messages: root.buffer ? root.buffer.messages : null
        events: root.events
    }

    ListView {
        id: list

        // Follow new messages only when the user is at the bottom
        property bool stick: true
        // Where the view was when it was last at the bottom
        property real stuckAt: 0
        // The row at the top of the view
        readonly property int firstVisible: {
            contentY
            count
            return indexAt(30, contentY + 12)
        }

        function scrollToEnd() {
            positionViewAtEnd()
            stick = true
            stuckAt = contentY
        }

        anchors.fill: parent
        clip: true
        model: root.buffer ? shown : null
        topMargin: 10
        bottomMargin: 10
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        onModelChanged: Qt.callLater(scrollToEnd)
        onCountChanged: if (stick) Qt.callLater(scrollToEnd)
        onContentYChanged: {
            stick = atYEnd || (contentY + height >= contentHeight + originY + bottomMargin - 24)
            if (stick)
                stuckAt = contentY
        }
        onHeightChanged: if (stick) Qt.callLater(scrollToEnd)
        // The last lines grow (their previews open) while the view is at the
        // bottom: it stays there. Not when it moved: the lines a scroll brings
        // change the height of the content before the scroll is told.
        onContentHeightChanged: if (stick && contentY === stuckAt) Qt.callLater(scrollToEnd)

        delegate: Item {
            id: line

            required property var time
            required property string timeText
            required property int kind
            required property string sender
            required property string senderColor
            required property string html
            required property bool highlight
            required property bool self
            required property var links
            required property bool previewOpen
            // To write previewOpen
            required property var model

            readonly property bool isSeparator: kind === MessageModel.Separator
            readonly property bool isMarker: kind === MessageModel.Marker
            readonly property bool isLine: !isSeparator && !isMarker
            readonly property bool isEvent: kind !== MessageModel.Message
                                            && kind !== MessageModel.Action
                                            && kind !== MessageModel.Notice
            readonly property int nickColumn: root.nickColumn
            // The links that can be previewed, three at most
            readonly property var previewLinks: root.previewsOffered && isLine && links
                                                ? Array.prototype.slice.call(links, 0, 3) : []
            readonly property bool previewsShown: previewOpen && previewLinks.length > 0

            width: ListView.view.width
            height: isSeparator ? 38
                  : isMarker ? 24
                  : Math.max(body.implicitHeight, 20) + (isEvent ? 2 : 6)
                    + (previewsShown ? previews.implicitHeight + 6 : 0)

            // Day separator
            Item {
                visible: line.isSeparator
                anchors.fill: parent

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: dayLabel.left
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    height: 1
                    color: Theme.border
                }
                Label {
                    id: dayLabel
                    anchors.centerIn: parent
                    text: line.isSeparator ? Theme.dayLabel(line.time) : ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    anchors.left: dayLabel.right
                    anchors.right: parent.right
                    anchors.leftMargin: 12
                    anchors.rightMargin: 20
                    anchors.verticalCenter: parent.verticalCenter
                    height: 1
                    color: Theme.border
                }
            }

            // "New messages": where the user left off
            Item {
                visible: line.isMarker
                anchors.fill: parent

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: newLabel.left
                    anchors.leftMargin: 16
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    height: 1
                    color: Theme.marker
                }
                Label {
                    id: newLabel
                    anchors.right: parent.right
                    anchors.rightMargin: 20
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("New messages")
                    color: Theme.marker
                    font.pixelSize: Theme.smallFontSize
                    font.weight: Font.DemiBold
                }
            }

            Rectangle {
                visible: line.isLine
                anchors.fill: parent
                color: line.highlight ? Theme.mentionBg : (hover.hovered ? Theme.hover : "transparent")

                Rectangle {
                    visible: line.highlight
                    width: 3
                    height: parent.height
                    color: Theme.mention
                }
            }

            HoverHandler { id: hover }

            Text {
                id: time
                visible: line.isLine && root.timeFormat.length > 0
                x: 16
                anchors.baseline: body.baseline
                text: visible ? Qt.formatTime(line.time, root.timeFormat) : ""
                color: Theme.textMuted
                font.family: Theme.monoFamily
                font.pixelSize: root.fontSize - 2

                // The full date. Shown once its text is set: a tooltip keeps
                // the text it had when it was asked to show
                HoverHandler { id: timeHover }
                ToolTip.visible: timeHover.hovered && ToolTip.text.length > 0
                ToolTip.delay: 400
                ToolTip.text: timeHover.hovered && line.isLine
                              ? line.time.toLocaleString(Qt.locale(), "dddd d MMMM yyyy, HH:mm:ss") : ""
            }

            Text {
                id: nick
                visible: line.isLine
                x: root.nickX
                width: line.nickColumn
                anchors.baseline: body.baseline
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideLeft
                font.weight: Font.DemiBold
                font.pixelSize: root.fontSize
                font.family: root.fontFamily
                text: {
                    switch (line.kind) {
                    case MessageModel.Message: return line.sender
                    case MessageModel.Action: return "•"
                    case MessageModel.Notice: return "-" + line.sender + "-"
                    case MessageModel.Join:
                    case MessageModel.Netjoin: return "→"
                    case MessageModel.Part:
                    case MessageModel.Quit:
                    case MessageModel.Kick:
                    case MessageModel.Netsplit: return "←"
                    case MessageModel.Error: return "!"
                    }
                    return "•"
                }
                color: {
                    switch (line.kind) {
                    case MessageModel.Message:
                    case MessageModel.Notice:
                    case MessageModel.Action: return AppSettings.nickColor(line.senderColor)
                    case MessageModel.Join:
                    case MessageModel.Netjoin: return Theme.join
                    case MessageModel.Part:
                    case MessageModel.Quit:
                    case MessageModel.Kick:
                    case MessageModel.Netsplit: return Theme.part
                    case MessageModel.Error: return Theme.error
                    }
                    return Theme.textMuted
                }
            }

            TextEdit {
                id: body
                visible: line.isLine
                x: nick.x + line.nickColumn + 14
                y: line.isEvent ? 1 : 3
                width: line.width - x - 20
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.RichText
                selectionColor: Theme.accent
                selectedTextColor: Theme.accentText
                font.pixelSize: line.isEvent ? root.fontSize - 1 : root.fontSize
                font.family: line.kind === MessageModel.Motd ? Theme.monoFamily : root.fontFamily
                font.italic: line.kind === MessageModel.Action
                color: line.kind === MessageModel.Error ? Theme.error
                     : line.isEvent ? Theme.textMuted
                     : Theme.text
                text: line.kind === MessageModel.Action
                      ? "<span style=\"color:" + AppSettings.nickColor(line.senderColor) + "; font-weight:600\">"
                        + line.sender + "</span> " + line.html
                      : line.html

                onLinkActivated: link => Qt.openUrlExternally(link)

                HoverHandler {
                    cursorShape: body.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.IBeamCursor
                }
            }

            // The previews of the links, once asked for
            Column {
                id: previews
                visible: line.previewsShown
                x: body.x
                y: body.y + Math.max(body.implicitHeight, 20) + 4
                spacing: 6

                Repeater {
                    model: line.previewsShown ? line.previewLinks : []
                    delegate: LinkPreview {
                        required property string modelData
                        url: modelData
                        maxWidth: Math.min(480, body.width)
                    }
                }
            }

            // Shows or hides the previews of the links: on the lines with
            // links, under the mouse
            AbstractButton {
                id: previewButton
                objectName: "previewButton"
                visible: line.previewLinks.length > 0 && hover.hovered
                anchors.right: parent.right
                anchors.rightMargin: 14
                y: 2
                implicitWidth: previewLabel.implicitWidth + leftPadding + rightPadding
                implicitHeight: previewLabel.implicitHeight + topPadding + bottomPadding
                leftPadding: 8
                rightPadding: 8
                topPadding: 2
                bottomPadding: 2
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onClicked: {
                    if (!line.previewOpen)
                        Client.previews.load(line.previewLinks)
                    line.model.previewOpen = !line.previewOpen
                }

                contentItem: Label {
                    id: previewLabel
                    text: line.previewOpen ? qsTr("Hide preview") : qsTr("Preview")
                    color: previewButton.hovered ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.smallFontSize
                }
                background: Rectangle {
                    radius: 6
                    color: previewButton.hovered ? Theme.selection : Theme.surface
                    border.color: Theme.border
                }
            }
        }
    }

    // The line between the nicks and the text: drag it to resize the nick
    // column, double-click it to put it back
    MouseArea {
        id: splitter

        property real pressX: 0
        property int pressWidth: 0

        visible: root.buffer !== null
        x: root.nickX + root.nickColumn + 7 - width / 2
        width: 10
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SplitHCursor

        onPressed: mouse => {
            pressX = mapToItem(root, mouse.x, 0).x
            pressWidth = root.nickColumn
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            const moved = Math.round(mapToItem(root, mouse.x, 0).x - pressX)
            root.nickColumnResized(Math.max(40, Math.min(pressWidth + moved, 400, root.width - 300)))
        }
        onDoubleClicked: root.nickColumnResized(150)

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 1
            height: parent.height
            color: splitter.pressed ? Theme.accent : Theme.textMuted
            opacity: splitter.pressed ? 0.9 : splitter.containsMouse ? 0.6 : 0
            Behavior on opacity { NumberAnimation { duration: 120 } }
        }
    }

    // The "new messages" line is above: go to it
    AbstractButton {
        id: newMessages

        readonly property int markerRow: shown.markerRow
        readonly property int lines: root.buffer ? root.buffer.messages.newLines : 0

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 10
        visible: markerRow >= 0 && lines > 0 && list.firstVisible > markerRow
        focusPolicy: Qt.NoFocus
        leftPadding: 14
        rightPadding: 14
        topPadding: 6
        bottomPadding: 6
        onClicked: {
            list.positionViewAtIndex(markerRow, ListView.Beginning)
            list.stick = false
        }

        contentItem: Label {
            text: "↑  " + (newMessages.lines === 1 ? qsTr("1 new message")
                                                    : qsTr("%1 new messages").arg(newMessages.lines))
            color: Theme.accentText
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.DemiBold
        }
        background: Rectangle {
            radius: height / 2
            color: newMessages.hovered ? Qt.lighter(Theme.marker, 1.1) : Theme.marker
        }
    }

    // Jump to the latest messages
    RoundButton {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 18
        visible: !list.stick && list.count > 0
        width: 40
        height: 40
        text: "↓"
        font.pixelSize: 18
        onClicked: list.scrollToEnd()
        background: Rectangle {
            radius: 20
            color: parent.hovered ? Theme.accent : Theme.surface
            border.color: Theme.border
        }
        contentItem: Label {
            text: parent.text
            font: parent.font
            color: Theme.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    // Empty state
    Column {
        anchors.centerIn: parent
        visible: !root.buffer
        spacing: 12

        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Welcome to adIRC")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Connect to a network to start chatting.")
            color: Theme.textSecondary
        }
        AppButton {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Add a server")
            primary: true
            onClicked: root.addServerRequested()
        }
    }
}
