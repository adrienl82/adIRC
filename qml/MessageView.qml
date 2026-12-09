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
    // The messages can be answered (IRCv3 +reply), reacted to (+draft/react):
    // those with an id, in a conversation of the server where we are
    readonly property IrcSession session: buffer ? buffer.session : null
    readonly property bool canReply: session !== null && session.canReply && !buffer.directChat
                                     && buffer.type !== Buffer.Server && buffer.active
    readonly property bool canReact: canReply && session.canReact
    // They can be deleted (IRCv3 draft/message-redaction): the user's own,
    // and those of others by a moderator of the channel; the server decides
    readonly property bool canRedact: session !== null && session.canRedact && !buffer.directChat
                                      && buffer.type !== Buffer.Server && buffer.active
    // The user's modes in the channel shown ("o", "h"...)
    property string ownModes: ""
    readonly property bool moderator: /[qaoh]/.test(ownModes)

    function readOwnModes() {
        ownModes = buffer && session && buffer.type === Buffer.Channel
                ? (buffer.users.member(session.nick).modes || "") : ""
    }
    onSessionChanged: readOwnModes()

    Connections {
        target: root.buffer ? root.buffer.users : null
        function onRowsInserted() { root.readOwnModes() }
        function onRowsRemoved() { root.readOwnModes() }
        function onModelReset() { root.readOwnModes() }
        function onDataChanged() { root.readOwnModes() }
    }
    Connections {
        target: root.session
        function onNickChanged() { root.readOwnModes() }
    }
    // The usual reactions, offered first
    readonly property var quickReactions: ["👍", "❤️", "😂", "😮", "😢", "🎉"]

    // The user answers a message: what they write next goes with it
    signal replyRequested()
    // The user would delete the message `msgid` of `sender` (theirs: own)
    signal redactRequested(var buffer, string msgid, string sender, bool own)
    // Escape in the messages: back to the field
    signal inputRequested()

    // F6: the keyboard in the messages, on the line it was on if it is
    // still shown, on the last one shown otherwise
    function focusMessages() {
        if (!buffer) {
            addServerButton.forceActiveFocus()
            return
        }
        if (list.count > 0) {
            const top = Math.max(0, list.indexAt(30, list.contentY + 14))
            const bottom = list.indexAt(30, list.contentY + list.height - 14)
            const last = list.stick || bottom < 0 ? list.count - 1 : bottom
            if (list.stick || list.currentIndex < top || list.currentIndex > last)
                list.currentIndex = last
        }
        list.forceActiveFocus()
    }

    function reactionText(reaction) {
        return (reaction.count === 1 ? qsTr("%1 reacted with %2") : qsTr("%1 reacted with %2", "several people"))
               .arg(reaction.nicks).arg(reaction.emoji)
    }

    // A line as a screen reader says it: what was said, what it answers,
    // its reactions, when
    function spokenLine(line) {
        const parts = [line.spoken]
        if (line.highlight)
            parts.push(qsTranslate("Theme", "mentions you"))
        if (line.isReply)
            parts.push(line.replySender !== "" ? qsTr("In reply to %1: %2").arg(line.replySender).arg(line.replyText)
                                               : qsTr("In reply to a message not shown here"))
        if (line.hasReactions) {
            for (let i = 0; i < line.reactions.length; ++i)
                parts.push(reactionText(line.reactions[i]))
        }
        parts.push(line.timeText)
        return parts.filter(part => part.length > 0).join(", ")
    }

    // The actions on the line the keyboard is on (Return, the Menu key)
    function openLineMenu() {
        const item = list.currentItem
        if (item && item.isLine)
            lineMenu.show(item)
    }

    // All the emoji, to react to `msgid`: by `item`, a button or a line
    function pickReaction(msgid, item) {
        reactPicker.msgid = msgid
        placeBy(reactPicker, item, reactPicker.implicitWidth, reactPicker.implicitHeight)
        reactPicker.open()
    }

    // Shows the message with this id, if it is here, for a moment
    function showMessage(msgid) {
        showRow(shown.rowOf(msgid), msgid)
    }

    // Shows the message `sender` said at `time`, its raw text `text` (a
    // mention), if it is here, for a moment: once the view has moved to the
    // end of a conversation it has just opened
    function showLine(time, sender, text) {
        Qt.callLater(() => showRow(shown.rowOfLine(time, sender, text), lineKey(time, sender, text)))
    }

    function lineKey(time, sender, text) {
        return new Date(time).getTime() + "\n" + sender + "\n" + text
    }

    // The line of `row` in the middle of the view, shown by `key` (its id,
    // or lineKey())
    function showRow(row, key) {
        if (row < 0)
            return
        list.positionViewAtIndex(row, ListView.Center)
        // A line of the last screen leaves the view at the end: it still
        // follows what comes
        list.stick = list.atEnd()
        list.flashed = key
        flashTimer.restart()
    }

    function reply(msgid) {
        if (!root.buffer)
            return
        root.buffer.replyTo(msgid)
        root.replyRequested()
    }

    function react(msgid, emoji) {
        if (root.buffer && root.canReact)
            root.session.toggleReaction(root.buffer, msgid, emoji)
    }

    // A popup by the button of a message: under it, or above it when there
    // is no room under it (never over it)
    function placeBy(popup, button, width, height) {
        const top = button.mapToItem(root, 0, 0)
        popup.x = Math.max(8, Math.min(top.x + button.width - width, root.width - width - 8))
        const below = top.y + button.height + 4
        popup.y = below + height + 8 <= root.height ? below : Math.max(8, top.y - height - 4)
    }

    // The box of the reactions, by the button of a message
    function openReactions(msgid, button) {
        reactBox.msgid = msgid
        reactBox.button = button
        placeBy(reactBox, button, reactBox.implicitWidth, reactBox.implicitHeight)
        reactBox.open()
    }

    // A small button on a message, under the mouse
    component LineButton: AbstractButton {
        id: lineButton
        implicitWidth: buttonLabel.implicitWidth + leftPadding + rightPadding
        implicitHeight: buttonLabel.implicitHeight + topPadding + bottomPadding
        leftPadding: 8
        rightPadding: 8
        topPadding: 2
        bottomPadding: 2
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        contentItem: Label {
            id: buttonLabel
            text: lineButton.text
            color: lineButton.hovered ? Theme.text : Theme.textSecondary
            font.pixelSize: Theme.smallFontSize
        }
        background: Rectangle {
            radius: 6
            color: lineButton.hovered ? Theme.selection : Theme.surface
            border.color: Theme.border
        }
    }

    color: Theme.bg

    TextMetrics {
        id: timeMetrics
        font.family: Theme.monoFamily
        font.pixelSize: root.fontSize - 2
        text: Qt.formatTime(new Date(2000, 0, 1, 23, 59, 59), root.timeFormat)
    }

    onBufferChanged: {
        reactBox.close()
        reactPicker.close()
        lineMenu.close()
        readOwnModes()
        Qt.callLater(list.scrollToEnd)
    }

    Timer {
        id: flashTimer
        interval: 1600
        onTriggered: list.flashed = ""
    }

    MessageFilter {
        id: shown
        messages: root.buffer ? root.buffer.messages : null
        events: root.events
    }

    ListView {
        id: list

        // Follow new messages only when the user is at the bottom
        property bool stick: true
        // The message shown for a moment (showRow): its id, or lineKey()
        property string flashed: ""
        // Where the view was when it was last at the bottom
        property real stuckAt: 0
        // The row at the top of the view
        readonly property int firstVisible: {
            contentY
            count
            return indexAt(30, contentY + 12)
        }

        // At the bottom, or nearly
        function atEnd() {
            return atYEnd || (contentY + height >= contentHeight + originY + bottomMargin - 24)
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
        objectName: "messageList"
        // The arrows go from line to line (below), and the view follows at
        // once
        keyNavigationEnabled: false
        highlightMoveDuration: 0
        highlightResizeDuration: 0
        Accessible.role: Accessible.List
        Accessible.name: root.buffer ? root.buffer.name : ""

        // The line `row`, from the keyboard; the view stays at the bottom
        // once there
        function goTo(row) {
            if (count === 0)
                return
            currentIndex = Math.max(0, Math.min(row, count - 1))
            if (currentIndex === count - 1)
                scrollToEnd()
        }

        Keys.onPressed: event => {
            // About a screen of lines
            const page = Math.max(1, indexAt(30, contentY + height - 14) - indexAt(30, contentY + 14))
            switch (event.key) {
            case Qt.Key_Up:
                goTo(currentIndex - 1)
                break
            case Qt.Key_Down:
                goTo(currentIndex + 1)
                break
            case Qt.Key_PageUp:
                goTo(currentIndex - page)
                break
            case Qt.Key_PageDown:
                goTo(currentIndex + page)
                break
            case Qt.Key_Home:
                goTo(0)
                break
            case Qt.Key_End:
                goTo(count - 1)
                break
            case Qt.Key_Escape:
                root.inputRequested()
                break
            // Its actions: reply, react, preview, copy, delete
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Menu:
                root.openLineMenu()
                break
            case Qt.Key_F10:
                if (!(event.modifiers & Qt.ShiftModifier))
                    return
                root.openLineMenu()
                break
            default:
                return
            }
            event.accepted = true
        }

        onModelChanged: Qt.callLater(scrollToEnd)
        onCountChanged: if (stick) Qt.callLater(scrollToEnd)
        onContentYChanged: {
            stick = atEnd()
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
            // Raw, with its formatting codes
            required property string text
            required property string html
            required property bool highlight
            required property bool self
            required property var links
            required property bool previewOpen
            required property string msgid
            required property string replyTo
            required property string replySender
            required property string replySenderColor
            required property string replyText
            required property var reactions
            required property bool redacted
            // Its text as a screen reader says it (MessageModel::spokenText)
            required property string spoken
            required property bool bot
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
            readonly property var previewLinks: root.previewsOffered && isLine && !redacted && links
                                                ? Array.prototype.slice.call(links, 0, 3) : []
            readonly property bool previewsShown: previewOpen && previewLinks.length > 0
            // An answer: the message it answers above it
            readonly property bool isReply: isLine && !isEvent && replyTo !== ""
            readonly property int quoteHeight: isReply ? quote.height + 2 : 0
            readonly property bool hasReactions: isLine && reactions !== undefined && reactions.length > 0
            readonly property bool canReply: root.canReply && isLine && !isEvent && msgid !== "" && !redacted
            readonly property bool canReact: root.canReact && canReply
            readonly property bool canDelete: root.canRedact && isLine && !isEvent && msgid !== "" && !redacted
                                              && (self || root.moderator)
            readonly property bool flashed: list.flashed !== ""
                                            && (list.flashed === msgid
                                                || list.flashed === root.lineKey(line.time, line.sender, line.text))
            // The keyboard is on it (F6, then the arrows), or on its menu
            readonly property bool keyboardCurrent: activeFocus || (lineMenu.visible && lineMenu.line === line)

            Accessible.role: Accessible.ListItem
            // (time is the id of a Text here: line.time)
            Accessible.name: line.isSeparator ? Theme.dayLabel(line.time)
                           : line.isMarker ? qsTr("New messages") : root.spokenLine(line)
            Accessible.focusable: true

            // Its text without formatting (Copy the text, in its menu)
            function plainText() {
                return body.getText(0, body.length)
            }

            width: ListView.view.width
            height: isSeparator ? 38
                  : isMarker ? 24
                  : Math.max(body.implicitHeight, 20) + (isEvent ? 2 : 6) + quoteHeight
                    + (previewsShown ? previews.implicitHeight + 6 : 0)
                    + (hasReactions ? reactionRow.height + 4 : 0)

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

            // Shown for a moment (showRow): a click on an answer's quote, or
            // on a mention
            Rectangle {
                visible: line.isLine && opacity > 0
                anchors.fill: parent
                color: Theme.selection
                opacity: line.flashed ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 400 } }
            }

            // The line the keyboard is on
            Rectangle {
                visible: line.keyboardCurrent
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                radius: 4
                color: "transparent"
                border.width: 1
                border.color: Theme.accent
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
                    case MessageModel.Action: return line.redacted ? line.sender : "•"
                    case MessageModel.Notice: return "-" + line.sender + "-"
                    case MessageModel.Join:
                    case MessageModel.Netjoin: return "→"
                    case MessageModel.Part:
                    case MessageModel.Quit:
                    case MessageModel.Kick:
                    case MessageModel.Netsplit: return "←"
                    case MessageModel.Error:
                    case MessageModel.Warning: return "!"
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
                    case MessageModel.Warning: return Theme.mention
                    }
                    return Theme.textMuted
                }
            }

            // A bot (IRCv3 bot mode): a badge before its nick
            Rectangle {
                objectName: "botBadge"
                visible: line.isLine && line.bot && (line.kind === MessageModel.Message
                                                     || line.kind === MessageModel.Notice)
                x: nick.x + nick.width - Math.min(nick.contentWidth, nick.width) - width - 5
                anchors.verticalCenter: nick.verticalCenter
                width: botLabel.implicitWidth + 8
                height: botLabel.implicitHeight + 2
                radius: 4
                color: "transparent"
                border.color: Theme.textMuted
                Label {
                    id: botLabel
                    anchors.centerIn: parent
                    text: qsTr("bot")
                    color: Theme.textMuted
                    font.pixelSize: Math.max(9, root.fontSize - 4)
                }
            }

            // The message it answers: a click shows it
            Item {
                id: quote
                objectName: "quote"
                visible: line.isReply
                x: body.x
                y: 3
                width: body.width
                height: quoteArrow.implicitHeight

                Text {
                    id: quoteArrow
                    text: "↪"
                    color: Theme.textMuted
                    font.pixelSize: root.fontSize - 2
                    font.family: root.fontFamily
                }
                Text {
                    id: quoteNick
                    visible: line.replySender !== ""
                    x: quoteArrow.width + 5
                    anchors.baseline: quoteArrow.baseline
                    text: line.replySender
                    color: AppSettings.nickColor(line.replySenderColor)
                    font.pixelSize: root.fontSize - 2
                    font.family: root.fontFamily
                    font.weight: Font.DemiBold
                }
                Text {
                    x: quoteNick.visible ? quoteNick.x + quoteNick.width + 6 : quoteArrow.width + 5
                    width: parent.width - x
                    anchors.baseline: quoteArrow.baseline
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: line.replySender !== "" ? line.replyText : qsTr("In reply to a message not shown here")
                    color: Theme.textSecondary
                    font.pixelSize: root.fontSize - 2
                    font.family: root.fontFamily
                    font.italic: line.replySender === ""
                }
                HoverHandler {
                    enabled: line.replySender !== ""
                    cursorShape: Qt.PointingHandCursor
                }
                TapHandler {
                    enabled: line.replySender !== ""
                    onTapped: root.showMessage(line.replyTo)
                }
            }

            TextEdit {
                id: body
                visible: line.isLine
                // The line says it
                Accessible.ignored: true
                x: nick.x + line.nickColumn + 14
                y: (line.isEvent ? 1 : 3) + line.quoteHeight
                width: line.width - x - 20
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.RichText
                selectionColor: Theme.accent
                selectedTextColor: Theme.accentText
                font.pixelSize: line.isEvent ? root.fontSize - 1 : root.fontSize
                font.family: line.kind === MessageModel.Motd ? Theme.monoFamily : root.fontFamily
                font.italic: line.kind === MessageModel.Action || line.redacted
                color: line.kind === MessageModel.Error ? Theme.error
                     : line.kind === MessageModel.Warning ? Theme.mention
                     : line.isEvent || line.redacted ? Theme.textMuted
                     : Theme.text
                text: line.kind === MessageModel.Action && !line.redacted
                      ? "<span style=\"color:" + AppSettings.nickColor(line.senderColor) + "; font-weight:600\">"
                        + line.sender + "</span> " + line.html
                      : line.html

                onLinkActivated: link => Client.openLink(link)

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

            // The reactions: who reacted, under the mouse; a click adds the
            // user's, or takes it back
            Flow {
                id: reactionRow
                visible: line.hasReactions
                x: body.x
                y: line.previewsShown ? previews.y + previews.implicitHeight + 6
                                      : body.y + Math.max(body.implicitHeight, 20) + 3
                width: body.width
                spacing: 4

                Repeater {
                    model: line.hasReactions ? line.reactions : []
                    delegate: AbstractButton {
                        id: chip

                        required property var modelData

                        objectName: "reaction"
                        Accessible.name: ToolTip.text
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: true
                        leftPadding: 7
                        rightPadding: 8
                        topPadding: 1
                        bottomPadding: 1
                        onClicked: root.react(line.msgid, modelData.emoji)

                        ToolTip.visible: hovered
                        ToolTip.delay: 300
                        ToolTip.text: root.reactionText(modelData)

                        contentItem: Row {
                            spacing: 4
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: chip.modelData.emoji
                                font.family: Theme.emojiFamily
                                font.pixelSize: root.fontSize
                                color: Theme.text
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: chip.modelData.count
                                color: chip.modelData.mine ? Theme.accent : Theme.textSecondary
                                font.pixelSize: Theme.smallFontSize
                                font.weight: Font.DemiBold
                            }
                        }
                        background: Rectangle {
                            radius: height / 2
                            color: chip.modelData.mine ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.16)
                                 : chip.hovered && root.canReact ? Theme.hover : Theme.surface
                            border.color: chip.modelData.mine ? Theme.accent : Theme.border
                        }
                    }
                }
            }

            // Under the mouse: answer the message, react to it, show or hide
            // the previews of its links
            Row {
                visible: hover.hovered && line.isLine
                anchors.right: parent.right
                anchors.rightMargin: 14
                y: 2
                spacing: 4

                LineButton {
                    objectName: "replyButton"
                    visible: line.canReply
                    text: qsTr("Reply")
                    onClicked: root.reply(line.msgid)
                }
                LineButton {
                    id: reactButton
                    objectName: "reactButton"
                    visible: line.canReact
                    text: qsTr("React")
                    onClicked: root.openReactions(line.msgid, reactButton)
                }
                LineButton {
                    objectName: "deleteButton"
                    visible: line.canDelete
                    text: qsTr("Delete")
                    onClicked: root.redactRequested(root.buffer, line.msgid, line.sender, line.self)
                }
                LineButton {
                    objectName: "previewButton"
                    visible: line.previewLinks.length > 0
                    text: line.previewOpen ? qsTr("Hide preview") : qsTr("Preview")
                    onClicked: {
                        if (!line.previewOpen)
                            Client.previews.load(line.previewLinks)
                        line.model.previewOpen = !line.previewOpen
                    }
                }
            }
        }
    }

    // The reactions offered for a message: the usual ones, and all the
    // others in the emoji box
    Popup {
        id: reactBox
        objectName: "reactBox"

        property string msgid: ""
        // The button it opened by: the emoji box opens by it too
        property Item button: null

        padding: 4
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            radius: 10
            color: Theme.panel
            border.color: Theme.border
        }
        contentItem: Row {
            objectName: "reactRow"
            spacing: 2

            Repeater {
                model: root.quickReactions
                delegate: AbstractButton {
                    id: quickReaction
                    required property string modelData
                    objectName: "quickReaction"
                    Accessible.name: modelData
                    width: 36
                    height: 34
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    onClicked: {
                        root.react(reactBox.msgid, modelData)
                        reactBox.close()
                    }
                    contentItem: Text {
                        text: quickReaction.modelData
                        font.family: Theme.emojiFamily
                        font.pixelSize: 19
                        color: Theme.text
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: 8
                        color: quickReaction.hovered ? Theme.hover : "transparent"
                    }
                }
            }
            AbstractButton {
                id: moreReactions
                objectName: "moreReactions"
                width: 36
                height: 34
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onClicked: {
                    reactPicker.msgid = reactBox.msgid
                    if (reactBox.button)
                        root.placeBy(reactPicker, reactBox.button, reactPicker.implicitWidth, reactPicker.implicitHeight)
                    reactBox.close()
                    reactPicker.open()
                }
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: qsTr("More emoji")
                Accessible.name: ToolTip.text
                contentItem: Text {
                    text: "…"
                    font.pixelSize: 18
                    color: moreReactions.hovered ? Theme.text : Theme.textSecondary
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: moreReactions.hovered ? Theme.hover : "transparent"
                }
            }
        }
    }

    EmojiPicker {
        id: reactPicker
        objectName: "reactPicker"
        property string msgid: ""
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onPicked: emoji => {
            root.react(msgid, emoji)
            close()
        }
    }

    // The actions on a line, from the keyboard: those of its buttons under
    // the mouse, and its text copied
    AppMenu {
        id: lineMenu
        objectName: "lineMenu"

        // The line as it was when the menu opened: its delegate may show
        // another one meanwhile
        property Item line: null
        property string key: ""
        property string msgid: ""
        property string sender: ""
        property bool self: false
        property bool canReply: false
        property bool canReact: false
        property bool canDelete: false
        property var previewLinks: []
        property bool previewOpen: false
        property string replyTo: ""
        property string plainText: ""

        function show(item) {
            line = item
            key = root.lineKey(item.time, item.sender, item.text)
            msgid = item.msgid
            sender = item.sender
            self = item.self
            canReply = item.canReply
            canReact = item.canReact
            canDelete = item.canDelete
            previewLinks = item.previewLinks
            previewOpen = item.previewOpen
            replyTo = item.isReply && item.replySender !== "" ? item.replyTo : ""
            plainText = item.plainText()
            // The reactions: a submenu, there when the line can have some
            for (let i = 0; i < count; ++i) {
                const menuItem = itemAt(i)
                if (menuItem && menuItem.subMenu === reactMenu)
                    menuItem.visible = canReact
            }
            // Under the start of its text
            const p = item.mapToItem(root, root.nickX + root.nickColumn + 14, Math.min(item.height, 40))
            popup(p.x, p.y)
            selectFirst()
        }

        AppMenuItem {
            visible: lineMenu.canReply
            text: qsTr("Reply")
            onTriggered: root.reply(lineMenu.msgid)
        }
        AppMenu {
            id: reactMenu
            title: qsTr("React")

            AppMenuItem {
                text: root.quickReactions[0]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: root.quickReactions[1]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: root.quickReactions[2]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: root.quickReactions[3]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: root.quickReactions[4]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: root.quickReactions[5]
                font.family: Theme.emojiFamily
                font.pixelSize: 17
                onTriggered: root.react(lineMenu.msgid, text)
            }
            AppMenuItem {
                text: qsTr("More emoji")
                onTriggered: root.pickReaction(lineMenu.msgid, lineMenu.line)
            }
        }
        AppMenuItem {
            visible: lineMenu.previewLinks.length > 0
            text: lineMenu.previewOpen ? qsTr("Hide preview") : qsTr("Preview")
            onTriggered: {
                const line = lineMenu.line
                if (!line || root.lineKey(line.time, line.sender, line.text) !== lineMenu.key)
                    return
                if (!lineMenu.previewOpen)
                    Client.previews.load(lineMenu.previewLinks)
                line.model.previewOpen = !lineMenu.previewOpen
            }
        }
        AppMenuItem {
            visible: lineMenu.replyTo !== ""
            text: qsTr("Show the message it answers")
            onTriggered: {
                const row = shown.rowOf(lineMenu.replyTo)
                root.showMessage(lineMenu.replyTo)
                if (row >= 0)
                    list.currentIndex = row
            }
        }
        AppMenuItem {
            text: qsTr("Copy the text")
            onTriggered: Client.copyText(lineMenu.plainText)
        }
        AppMenuItem {
            visible: lineMenu.canDelete
            danger: true
            text: qsTr("Delete")
            onTriggered: root.redactRequested(root.buffer, lineMenu.msgid, lineMenu.sender, lineMenu.self)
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
        text: lines === 1 ? qsTr("1 new message") : qsTr("%1 new messages").arg(lines)
        onClicked: {
            list.positionViewAtIndex(markerRow, ListView.Beginning)
            list.stick = false
        }

        contentItem: Label {
            text: "↑  " + newMessages.text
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
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Go to the latest messages")
        Accessible.name: ToolTip.text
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
            id: addServerButton
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Add a server")
            primary: true
            onClicked: root.addServerRequested()
        }
    }
}
