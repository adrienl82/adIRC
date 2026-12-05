// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Rectangle {
    id: root

    property Buffer buffer

    // History
    property var history: []
    property int historyIndex: -1
    property string draft: ""

    // Tab completion
    property var completions: []
    property int completionIndex: -1
    property string completionPrefix: ""
    property string completionSuffix: ""

    function focusInput() { field.forceActiveFocus() }

    // Puts text in the field (e.g. "/join #") with the cursor at the end
    function prefill(text) {
        field.text = text
        field.cursorPosition = text.length
        resetCompletion()
        field.forceActiveFocus()
        suggestions.refresh(field.text, field.cursorPosition)
    }

    function resetCompletion() { completionIndex = -1 }

    // Puts text at the cursor, in place of the selection
    function insertText(text) {
        if (field.selectedText.length > 0)
            field.remove(field.selectionStart, field.selectionEnd)
        const position = field.cursorPosition
        field.insert(position, text)
        field.cursorPosition = position + text.length
        resetCompletion()
    }

    // Puts the chosen suggestion in place of the word being typed
    function acceptSuggestion(index) {
        const item = suggestions.items[index]
        if (!item)
            return
        const start = suggestions.start
        const text = field.text
        const after = text.substring(suggestions.end)
        const suffix = item.suffix || ""
        let insert = item.insert
        let cursor
        if (suffix.length > 0 && after.startsWith(" ")) {
            // Keep the space that is already there
            insert += suffix.replace(/\s+$/, "")
            cursor = start + insert.length + 1
        } else {
            insert += suffix
            cursor = start + insert.length
        }
        field.text = text.substring(0, start) + insert + after
        field.cursorPosition = cursor
        resetCompletion()
        field.forceActiveFocus()
        suggestions.refresh(field.text, field.cursorPosition)
    }

    // Enter with the suggestions open completes the word, unless the selected
    // suggestion is already what is written: then the line is sent
    function enterWithSuggestions() {
        const item = suggestions.items[suggestions.selected]
        if (item && !(item.final && suggestions.token === item.insert)) {
            acceptSuggestion(suggestions.selected)
            return true
        }
        suggestions.close()
        return false
    }

    function complete(step) {
        if (!buffer)
            return
        if (completionIndex < 0) {
            const pos = field.cursorPosition
            const before = field.text.substring(0, pos)
            const start = before.search(/\S+$/)
            if (start < 0)
                return
            const word = before.substring(start)
            let list = []
            if (word.startsWith("#")) {
                const results = Client.searchBuffers(word)
                for (const r of results)
                    if (r.type === Buffer.Channel && r.name.toLowerCase().startsWith(word.toLowerCase()))
                        list.push(r.name)
            } else if (buffer.type === Buffer.Channel) {
                list = buffer.users.complete(word)
            } else if (buffer.type === Buffer.Query) {
                // A direct chat is named "=nick"
                const nick = buffer.directChat ? buffer.name.substring(1) : buffer.name
                if (nick.toLowerCase().startsWith(word.toLowerCase()))
                    list = [nick]
            }
            if (list.length === 0)
                return
            completions = list
            completionPrefix = field.text.substring(0, start)
            completionSuffix = field.text.substring(pos)
            completionIndex = step > 0 ? 0 : list.length - 1
        } else {
            completionIndex = (completionIndex + step + completions.length) % completions.length
        }
        const value = completions[completionIndex]
        const isNickAtStart = completionPrefix.length === 0 && !value.startsWith("#")
        const separator = completionSuffix.startsWith(" ") ? "" : (isNickAtStart ? ": " : " ")
        field.text = completionPrefix + value + separator + completionSuffix
        field.cursorPosition = completionPrefix.length + value.length + separator.length
    }

    implicitHeight: field.implicitHeight + 28
    color: Theme.bg

    onBufferChanged: suggestions.close()

    AppTextField {
        id: field

        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: 6
        anchors.bottomMargin: 16
        leftPadding: 16
        rightPadding: 50
        topPadding: 11
        bottomPadding: 11
        enabled: root.buffer !== null
        placeholderText: !root.buffer ? ""
                         : root.buffer.type === Buffer.Server ? qsTr("Type a command, e.g. /join #channel")
                         : root.buffer.directChat ? qsTr("Message %1 directly").arg(root.buffer.name.substring(1))
                         : qsTr("Message %1").arg(root.buffer.name)

        background: Rectangle {
            radius: 10
            color: Theme.surface
            border.width: 1
            border.color: field.activeFocus ? Theme.accent : Theme.border
        }

        onTextEdited: {
            root.resetCompletion()
            suggestions.refresh(text, cursorPosition)
        }
        onCursorPositionChanged: if (suggestions.visible) suggestions.refresh(text, cursorPosition)

        onAccepted: {
            suggestions.close()
            if (text.length === 0)
                return
            Client.sendInput(text)
            if (root.history[0] !== text)
                root.history.unshift(text)
            if (root.history.length > 200)
                root.history.pop()
            root.historyIndex = -1
            root.resetCompletion()
            text = ""
        }

        Keys.onTabPressed: event => {
            if (suggestions.visible)
                root.acceptSuggestion(suggestions.selected)
            else
                root.complete(1)
        }
        Keys.onBacktabPressed: event => {
            if (suggestions.visible)
                suggestions.move(-1)
            else
                root.complete(-1)
        }
        Keys.onReturnPressed: event => { event.accepted = suggestions.visible && root.enterWithSuggestions() }
        Keys.onEnterPressed: event => { event.accepted = suggestions.visible && root.enterWithSuggestions() }
        Keys.onEscapePressed: event => {
            if (suggestions.visible)
                suggestions.dismiss()
            else
                event.accepted = false
        }

        Keys.onUpPressed: event => {
            if (suggestions.visible) {
                suggestions.move(-1)
                return
            }
            if (root.history.length === 0)
                return
            if (root.historyIndex < 0)
                root.draft = text
            root.historyIndex = Math.min(root.historyIndex + 1, root.history.length - 1)
            text = root.history[root.historyIndex]
            root.resetCompletion()
        }

        Keys.onDownPressed: event => {
            if (suggestions.visible) {
                suggestions.move(1)
                return
            }
            if (root.historyIndex < 0)
                return
            root.historyIndex -= 1
            text = root.historyIndex < 0 ? root.draft : root.history[root.historyIndex]
            root.resetCompletion()
        }

        // Opens the emoji box
        AbstractButton {
            id: emojiButton
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 34
            height: 30
            focusPolicy: Qt.NoFocus
            onClicked: emojiPicker.opened ? emojiPicker.close() : emojiPicker.open()

            ToolTip.visible: hovered && !emojiPicker.visible
            ToolTip.delay: 600
            ToolTip.text: qsTr("Emoji")

            contentItem: Text {
                text: "🙂"
                font.family: Theme.emojiFamily
                font.pixelSize: 18
                opacity: emojiButton.hovered || emojiPicker.visible ? 1 : 0.55
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: emojiButton.hovered || emojiPicker.visible ? Theme.hover : "transparent"
            }
        }
    }

    CompletionPopup {
        id: suggestions
        buffer: root.buffer
        x: field.x
        y: field.y - height - 4
        width: Math.min(field.width, 640)
        onChosen: index => root.acceptSuggestion(index)
    }

    EmojiPicker {
        id: emojiPicker
        x: field.x + field.width - width
        y: field.y - height - 4
        onPicked: emoji => root.insertText(emoji)
        onClosed: root.focusInput()
    }
}
