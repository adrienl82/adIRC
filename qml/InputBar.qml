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
    }

    function resetCompletion() { completionIndex = -1 }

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
            } else if (buffer.type === Buffer.Query
                       && buffer.name.toLowerCase().startsWith(word.toLowerCase())) {
                list = [buffer.name]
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

    AppTextField {
        id: field

        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: 6
        anchors.bottomMargin: 16
        leftPadding: 16
        rightPadding: 16
        topPadding: 11
        bottomPadding: 11
        enabled: root.buffer !== null
        placeholderText: !root.buffer ? ""
                         : root.buffer.type === Buffer.Server ? qsTr("Type a command, e.g. /join #channel")
                         : qsTr("Message %1").arg(root.buffer.name)

        background: Rectangle {
            radius: 10
            color: Theme.surface
            border.width: 1
            border.color: field.activeFocus ? Theme.accent : Theme.border
        }

        onTextEdited: root.resetCompletion()

        onAccepted: {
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

        Keys.onTabPressed: event => { root.complete(1); event.accepted = true }
        Keys.onBacktabPressed: event => { root.complete(-1); event.accepted = true }

        Keys.onUpPressed: event => {
            if (root.history.length === 0)
                return
            if (root.historyIndex < 0)
                root.draft = text
            root.historyIndex = Math.min(root.historyIndex + 1, root.history.length - 1)
            text = root.history[root.historyIndex]
            root.resetCompletion()
        }

        Keys.onDownPressed: event => {
            if (root.historyIndex < 0)
                return
            root.historyIndex -= 1
            text = root.historyIndex < 0 ? root.draft : root.history[root.historyIndex]
            root.resetCompletion()
        }
    }
}
