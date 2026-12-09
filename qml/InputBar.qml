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

    // Text put in the field by adIRC (history, completion...), not typed
    property bool settingText: false
    // A formatting command changes the text: the formatting box stays open
    property bool formatting: false

    // The field grows with the message, up to this many lines
    readonly property int maxLines: 6

    // Formatting codes, as IrcFormatter has them
    readonly property int bold: 0x02
    readonly property int italic: 0x1D
    readonly property int underline: 0x1F
    readonly property int reverse: 0x16

    // The formatting markers (␂ bold, ␃ color...): not part of a word
    readonly property string markers: "␂␃␄␏␑␖␝␞␟"

    function focusInput() { field.forceActiveFocus() }

    // The others may be told that the user writes (IRCv3 typing): never
    // what, nothing for a command
    function noteInput() {
        if (AppSettings.input.sendTyping)
            Client.noteInput(field.text, root.buffer)
    }

    // Who is writing here: "alice is typing…", for one, two, three, more
    function typingText(nicks) {
        switch (nicks.length) {
        case 0:
            return ""
        case 1:
            return qsTr("%1 is typing…").arg(nicks[0])
        case 2:
            return qsTr("%1 and %2 are typing…").arg(nicks[0]).arg(nicks[1])
        case 3:
            return qsTr("%1, %2 and %3 are typing…").arg(nicks[0]).arg(nicks[1]).arg(nicks[2])
        default:
            return qsTr("Several people are typing…")
        }
    }

    // Our nick, on the left of the field (not connected: the one the next
    // connection asks for). A double-click writes another one in its place.
    readonly property string nick: buffer && buffer.session ? buffer.session.nick : ""
    // Marked away on this network (by the user, or while they are away)
    readonly property bool away: buffer && buffer.session ? buffer.session.away : false
    property bool editingNick: false

    function editNick() {
        nickEditor.text = nick
        editingNick = true
        nickPopup.open()
        nickEditor.selectAll()
        nickEditor.forceActiveFocus()
    }

    // Enter: the nick written, if it is another one
    function applyNick() {
        if (!editingNick)
            return
        const wanted = nickEditor.text.trim()
        editingNick = false
        nickPopup.close()
        if (wanted.length > 0 && wanted !== nick)
            Client.runCommand(buffer, "/nick " + wanted)
        focusInput()
    }

    // Escape, or a click elsewhere: unchanged
    function cancelNick(refocus) {
        if (!editingNick)
            return
        editingNick = false
        nickPopup.close()
        if (refocus)
            focusInput()
    }

    // Sets the text of the field, with the cursor at the end or at `cursor`
    function setText(text, cursor) {
        settingText = true
        field.text = text
        field.cursorPosition = cursor === undefined ? text.length : cursor
        settingText = false
    }

    // Puts text in the field (e.g. "/join #") with the cursor at the end
    function prefill(text) {
        setText(text)
        resetCompletion()
        field.forceActiveFocus()
        suggestions.refresh(field.text, field.cursorPosition)
    }

    function resetCompletion() { completionIndex = -1 }

    // Puts text at the cursor, in place of the selection
    function insertText(text) {
        settingText = true
        if (field.selectedText.length > 0)
            field.remove(field.selectionStart, field.selectionEnd)
        const position = field.cursorPosition
        field.insert(position, text)
        field.cursorPosition = position + text.length
        settingText = false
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
        setText(text.substring(0, start) + insert + after, cursor)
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
            const start = before.search(new RegExp("[^\\s" + markers + "]+$"))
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
        // At the start, after formatting codes maybe (␂, ␃04...)
        const isNickAtStart = new RegExp("^[" + markers + "0-9,]*$").test(completionPrefix) && !value.startsWith("#")
        const separator = completionSuffix.startsWith(" ") ? "" : (isNickAtStart ? ": " : " ")
        setText(completionPrefix + value + separator + completionSuffix,
                completionPrefix.length + value.length + separator.length)
    }

    // Sends the text, and keeps it in the history. More lines than
    // AppSettings.linesWithoutAsking at once (a paste): asked first.
    function send() {
        suggestions.close()
        formatBox.close()
        const text = field.text
        if (text.length === 0)
            return
        if (AppSettings.input.confirmLines) {
            const outgoing = Client.outgoing(text, root.buffer)
            if (outgoing.lines > AppSettings.linesWithoutAsking) {
                // A direct chat is named "=nick"
                linesDialog.ask(outgoing.lines, outgoing.messages,
                                buffer.directChat ? buffer.name.substring(1) : buffer.name)
                return
            }
        }
        sendText(text, text)
    }

    // Sends `text`, `written` going to the history
    function sendText(text, written) {
        Client.sendInput(text, root.buffer)
        if (history[0] !== written)
            history.unshift(written)
        if (history.length > 200)
            history.pop()
        historyIndex = -1
        resetCompletion()
        setText("")
    }

    function returnPressed(event) {
        if (event.modifiers & Qt.ShiftModifier) {
            // Another line: a message of its own, or a line of the same one
            // where the server takes messages of several lines
            insertText("\n")
            return
        }
        if (suggestions.visible && enterWithSuggestions())
            return
        if (formatBox.visible) {
            const chosen = formatBox.chooseCurrent()
            formatBox.close()
            if (chosen)
                return
        }
        send()
    }

    // The formatting commands, on the selection or on what is typed next
    function format(command) {
        formatting = true
        const selection = command(field.selectionStart, field.selectionEnd)
        formatting = false
        if (selection.start === selection.end)
            field.cursorPosition = selection.end
        else
            field.select(selection.start, selection.end)
        resetCompletion()
    }

    function toggleStyle(code) { format((start, end) => formatter.toggle(code, start, end)) }
    function setColor(fg, bg) { format((start, end) => formatter.setColor(fg, bg, start, end)) }
    function clearFormatting() { format((start, end) => formatter.clear(start, end)) }

    function openFormatting(fromKeyboard) {
        emojiPicker.close()
        suggestions.close()
        formatBox.openWith(fromKeyboard)
    }

    // The words that are not in the dictionary (Client.spelling), as
    // {start, length}: a wave under each. The word being written waits.
    property var spellErrors: []

    function checkSpelling() {
        const errors = buffer ? Client.spelling.check(field.text, field.cursorPosition, buffer) : []
        if (JSON.stringify(errors) !== JSON.stringify(spellErrors))
            spellErrors = errors
    }

    // Where the waves go: a piece for each line a word is on. The words
    // found in a text since cut shorter wait for the next check.
    function spellPieces(errors) {
        const pieces = []
        for (const error of errors) {
            if (error.start + error.length > field.length)
                continue
            let piece = null
            for (let i = error.start; i < error.start + error.length; ++i) {
                const a = field.positionToRectangle(i)
                const b = field.positionToRectangle(i + 1)
                // The last letter of a line: the next position is on the next one
                const right = Math.abs(b.y - a.y) < 1 ? b.x : a.x + metrics.averageCharacterWidth
                if (piece !== null && Math.abs(piece.top - a.y) < 1) {
                    piece.right = right
                } else {
                    if (piece !== null)
                        pieces.push(piece)
                    piece = { left: a.x, right: right, top: a.y }
                }
            }
            if (piece !== null)
                pieces.push(piece)
        }
        return pieces.map(p => ({ x: p.left, y: p.top + metrics.ascent + 1, width: Math.max(4, p.right - p.left) }))
    }
    // Laid out again when the field is
    readonly property var spellWaves: spellPieces(spellErrors, field.width, field.contentHeight, field.font.pixelSize)

    // Right-click in the field, or the menu key: what the word underlined
    // there could be (the one being written too), then cut, copy, paste
    function openInputMenu(x, y, fromKeyboard) {
        const position = fromKeyboard ? field.cursorPosition : field.positionAt(x, y)
        const errors = buffer ? Client.spelling.check(field.text, -1, buffer) : []
        let error = null
        for (const e of errors) {
            if (position >= e.start && position <= e.start + e.length)
                error = e
        }
        inputMenu.error = error
        inputMenu.word = error ? field.text.substr(error.start, error.length) : ""
        inputMenu.suggestions = error ? Client.spelling.suggestions(inputMenu.word) : []
        inputMenu.show(x, y)
        if (fromKeyboard)
            inputMenu.selectFirst()
    }

    // The word underlined, if it is still there, in place of `replacement`
    function replaceWord(error, word, replacement) {
        if (!error || field.text.substr(error.start, error.length) !== word)
            return
        field.remove(error.start, error.start + error.length)
        field.insert(error.start, replacement)
        field.cursorPosition = error.start + replacement.length
    }

    // The message answered, shown above the field
    readonly property bool replying: buffer !== null && buffer.replyMsgid !== ""
    // To a screen reader, when the field has the keyboard already (it says
    // the answer with the field otherwise)
    onReplyingChanged: if (replying && field.activeFocus)
                           field.Accessible.announce(qsTranslate("MessageModel", "%1: %2")
                                                     .arg(qsTr("Replying to %1").arg(buffer.replySender))
                                                     .arg(buffer.replyText))

    implicitHeight: frame.implicitHeight + 22 + (replying ? replyBar.height + 4 : 0)
    color: Theme.bg

    onBufferChanged: {
        suggestions.close()
        formatBox.close()
        inputMenu.close()
        Qt.callLater(checkSpelling)
        cancelNick(false)
        linesDialog.close()
    }

    // Turned off: those told the user was writing are told they no longer are
    Connections {
        target: AppSettings.input
        function onSendTypingChanged() {
            if (!AppSettings.input.sendTyping)
                Client.noteInput("", root.buffer)
        }
    }

    // Another dictionary, a word added or ignored, checking turned on or off
    Connections {
        target: Client.spelling
        function onRevisionChanged() { root.checkSpelling() }
    }

    AppMenu {
        id: inputMenu
        objectName: "inputMenu"

        // The word wrong there ({start, length}) or null, as written, and
        // what it could be
        property var error: null
        property string word: ""
        property var suggestions: []

        function show(x, y) {
            for (let i = 0; i < count; ++i) {
                const item = itemAt(i)
                if (item && item.action === spellingAction)
                    item.visible = Client.spelling.available
                else if (item && item.subMenu === dictionaryMenu)
                    item.visible = Client.spelling.available && Client.spelling.languages.length > 1
            }
            popup(field, x, y)
        }

        onClosed: field.forceActiveFocus()

        // What the word could be, six at most (SpellChecker::suggestions):
        // items of their own, not inserted, which a Menu takes badly
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[0] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[1] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[2] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[3] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[4] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            readonly property string suggestion: inputMenu.suggestions[5] ?? ""
            visible: suggestion.length > 0
            text: suggestion
            onTriggered: root.replaceWord(inputMenu.error, inputMenu.word, suggestion)
        }
        AppMenuItem {
            visible: inputMenu.error !== null && inputMenu.suggestions.length === 0
            enabled: false
            text: qsTr("No suggestions")
        }
        AppMenuItem {
            visible: inputMenu.error !== null
            text: qsTr("Add to the dictionary")
            onTriggered: Client.spelling.addWord(inputMenu.word)
        }
        AppMenuItem {
            visible: inputMenu.error !== null
            text: qsTr("Ignore")
            onTriggered: Client.spelling.ignoreWord(inputMenu.word)
        }
        AppMenuSeparator { visible: inputMenu.error !== null }
        AppMenuItem {
            text: qsTr("Cut")
            hint: "Ctrl+X"
            enabled: field.selectedText.length > 0
            onTriggered: field.cut()
        }
        AppMenuItem {
            text: qsTr("Copy")
            hint: "Ctrl+C"
            enabled: field.selectedText.length > 0
            onTriggered: field.copy()
        }
        AppMenuItem {
            text: qsTr("Paste")
            hint: "Ctrl+V"
            enabled: field.canPaste
            onTriggered: field.paste()
        }
        AppMenuItem {
            text: qsTr("Select all")
            hint: "Ctrl+A"
            enabled: field.length > 0
            onTriggered: field.selectAll()
        }
        AppMenuSeparator { visible: Client.spelling.available }
        SettingAction {
            id: spellingAction
            target: Client.spelling
            setting: "enabled"
            text: qsTr("Check the spelling")
        }
        AppMenu {
            id: dictionaryMenu
            title: qsTr("Dictionary")

            Instantiator {
                model: Client.spelling.languages
                delegate: AppAction {
                    required property var modelData
                    text: modelData.name
                    checkable: true
                    checked: Client.spelling.current === modelData.tag
                    onTriggered: {
                        Client.spelling.language = modelData.tag
                        checked = Qt.binding(() => Client.spelling.current === modelData.tag)
                    }
                }
                onObjectAdded: (index, object) => dictionaryMenu.insertAction(index, object)
                onObjectRemoved: (index, object) => dictionaryMenu.removeAction(object)
            }
        }
    }

    // Several lines at once: sent, on one line, or kept to be changed
    SendLinesDialog {
        id: linesDialog
        onSendRequested: root.sendText(field.text, field.text)
        onOneLineRequested: {
            const lines = field.text.split(/\r\n|\r|\n/).map(l => l.trim()).filter(l => l.length > 0)
            root.sendText(lines.join(" "), field.text)
        }
        onClosed: field.forceActiveFocus()
    }

    InputFormatter {
        id: formatter
        document: field.textDocument
        codeColor: Theme.textMuted
        textColor: Theme.text
        backgroundColor: Theme.surface
        monoFamily: Theme.monoFamily
    }

    FontMetrics {
        id: metrics
        font: field.font
    }

    // What the user writes answers this message (IRCv3 +reply): ✕ or Escape
    // answers none
    Rectangle {
        id: replyBar
        objectName: "replyBar"
        visible: root.replying
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: 6
        height: 30
        radius: 8
        color: Theme.surface
        border.color: Theme.border

        Text {
            id: replyArrow
            x: 12
            anchors.verticalCenter: parent.verticalCenter
            text: "↪"
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize + 1
        }
        Text {
            id: replyWho
            x: replyArrow.x + replyArrow.width + 6
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: root.replying ? qsTr("Replying to %1").arg(root.buffer.replySender) : ""
            color: Theme.text
            font.pixelSize: Theme.smallFontSize + 1
            font.weight: Font.DemiBold
        }
        Text {
            x: replyWho.x + replyWho.width + 8
            width: cancelReply.x - x - 8
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: root.replying ? root.buffer.replyText : ""
            color: Theme.textSecondary
            font.pixelSize: Theme.smallFontSize + 1
        }
        AbstractButton {
            id: cancelReply
            objectName: "cancelReply"
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            width: 26
            height: 24
            focusPolicy: Qt.NoFocus
            hoverEnabled: true
            onClicked: {
                root.buffer.cancelReply()
                root.focusInput()
            }
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Do not reply (%1)").arg(qsTr("Esc", "key"))
            Accessible.name: ToolTip.text
            contentItem: Text {
                text: "✕"
                color: cancelReply.hovered ? Theme.text : Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 6
                color: cancelReply.hovered ? Theme.hover : "transparent"
            }
        }
    }

    // The field: one line, and more as the message grows
    Rectangle {
        id: frame

        implicitHeight: Math.min(field.implicitHeight,
                                 field.topPadding + field.bottomPadding + root.maxLines * metrics.lineSpacing)
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: 6 + (root.replying ? replyBar.height + 4 : 0)
        anchors.bottomMargin: 16
        radius: 10
        color: Theme.surface
        border.width: 1
        border.color: field.activeFocus ? Theme.accent : Theme.border

        // Our nick: a double-click changes it
        Item {
            id: nickBox
            visible: root.nick.length > 0
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            // Editing: the field moves aside
            width: root.editingNick ? nickPopup.width : nickButton.width
            height: 30

            AbstractButton {
                id: nickButton
                objectName: "nickButton"
                width: Math.min(implicitContentWidth + leftPadding + rightPadding, 180)
                height: parent.height
                leftPadding: 10
                rightPadding: 10
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onDoubleClicked: root.editNick()
                Accessible.name: root.nick
                Accessible.description: ToolTip.text

                ToolTip.visible: hovered && !root.editingNick
                ToolTip.delay: 600
                ToolTip.text: root.away
                              ? qsTr("Away: %1").arg(root.buffer.session.awayMessage) + "
"
                                + qsTr("Your nickname: double-click to change it")
                              : qsTr("Your nickname: double-click to change it")

                contentItem: Text {
                    text: root.nick
                    color: nickButton.hovered ? Theme.text : root.away ? Theme.textMuted : Theme.textSecondary
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.DemiBold
                    font.italic: root.away
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: nickButton.hovered ? Theme.hover : "transparent"
                }
            }

            // Written in its place; a click elsewhere puts it back
            Popup {
                id: nickPopup
                width: Math.max(nickButton.width, 90,
                                Math.min(nickEditor.contentWidth + nickEditor.leftPadding + nickEditor.rightPadding + 4, 220))
                height: parent.height
                padding: 0
                focus: true
                closePolicy: Popup.CloseOnPressOutside
                background: null
                onClosed: root.cancelNick(true)

                contentItem: AppTextField {
                    id: nickEditor
                    objectName: "nickEditor"
                    leftPadding: 10
                    rightPadding: 10
                    topPadding: 0
                    bottomPadding: 0
                    verticalAlignment: TextInput.AlignVCenter
                    font.weight: Font.DemiBold
                    maximumLength: 64
                    // A nick is one word
                    validator: RegularExpressionValidator { regularExpression: /\S*/ }
                    onAccepted: root.applyNick()
                    Keys.onEscapePressed: root.cancelNick(true)
                }
            }
        }

        Rectangle {
            id: nickDivider
            visible: nickBox.visible
            anchors.left: nickBox.right
            anchors.leftMargin: 4
            anchors.verticalCenter: nickBox.verticalCenter
            width: 1
            height: 18
            color: Theme.border
        }

        ScrollView {
            id: scroll
            anchors.left: nickBox.visible ? nickDivider.right : parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: buttons.left
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            TextArea {
                id: field

                // Read by screen readers: where the message goes, and what it
                // answers
                Accessible.name: placeholderText
                Accessible.description: root.replying ? qsTranslate("MessageModel", "%1: %2").arg(replyWho.text)
                                                        .arg(root.buffer.replyText) : ""

                leftPadding: nickBox.visible ? 10 : 16
                rightPadding: 4
                topPadding: 14
                bottomPadding: 14
                wrapMode: TextArea.Wrap
                textFormat: TextEdit.PlainText
                selectByMouse: true
                color: Theme.text
                placeholderTextColor: Theme.textMuted
                selectionColor: Theme.accent
                selectedTextColor: Theme.accentText
                font.pixelSize: Theme.fontSize
                background: null
                enabled: root.buffer !== null
                placeholderText: !root.buffer ? ""
                                 : root.buffer.type === Buffer.Server ? qsTr("Type a command, e.g. /join #channel")
                                 : root.buffer.directChat ? qsTr("Message %1 directly").arg(root.buffer.name.substring(1))
                                 : root.buffer.type === Buffer.Channel ? qsTr("Message %1", "channel").arg(root.buffer.name)
                                 : qsTr("Message %1", "person").arg(root.buffer.name)

                onTextChanged: {
                    // Put there too (completion, history): the message changes
                    root.noteInput()
                    Qt.callLater(root.checkSpelling)
                    if (root.settingText)
                        return
                    root.resetCompletion()
                    suggestions.refresh(text, cursorPosition)
                    if (!root.formatting)
                        formatBox.close()
                }
                onCursorPositionChanged: {
                    if (suggestions.visible)
                        suggestions.refresh(text, cursorPosition)
                    // The word left is checked
                    Qt.callLater(root.checkSpelling)
                }

                // Under each word that is not in the dictionary
                Repeater {
                    // A count: the waves stay while only where they go changes
                    model: root.spellWaves.length

                    Canvas {
                        required property int index
                        readonly property var wave: root.spellWaves[index]
                        x: wave ? wave.x : 0
                        y: wave ? wave.y : 0
                        width: wave ? wave.width : 0
                        height: 4
                        onWidthChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.strokeStyle = Theme.error
                            ctx.lineWidth = 1.2
                            ctx.beginPath()
                            ctx.moveTo(0, 3)
                            for (let x = 2; x <= width + 2; x += 2)
                                ctx.lineTo(x, (x / 2) % 2 === 0 ? 3 : 1)
                            ctx.stroke()
                        }
                    }
                }

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: eventPoint => root.openInputMenu(eventPoint.position.x, eventPoint.position.y, false)
                }

                // Formatting: Ctrl+B bold, Ctrl+I italic, Ctrl+U underline,
                // Ctrl+R reverse, Ctrl+O plain, Ctrl+Shift+K the colors
                Keys.onPressed: event => {
                    // The menu of the field, at the cursor
                    if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
                        event.accepted = true
                        root.openInputMenu(cursorRectangle.x, cursorRectangle.y + cursorRectangle.height, true)
                        return
                    }
                    if (!(event.modifiers & Qt.ControlModifier) || (event.modifiers & Qt.AltModifier))
                        return
                    const shift = (event.modifiers & Qt.ShiftModifier) !== 0
                    event.accepted = true
                    if (shift && event.key === Qt.Key_K) {
                        if (formatBox.visible)
                            formatBox.close()
                        else
                            root.openFormatting(true)
                    } else if (!shift && event.key === Qt.Key_B) {
                        root.toggleStyle(root.bold)
                    } else if (!shift && event.key === Qt.Key_I) {
                        root.toggleStyle(root.italic)
                    } else if (!shift && event.key === Qt.Key_U) {
                        root.toggleStyle(root.underline)
                    } else if (!shift && event.key === Qt.Key_R) {
                        root.toggleStyle(root.reverse)
                    } else if (!shift && event.key === Qt.Key_O) {
                        root.clearFormatting()
                    } else {
                        event.accepted = false
                    }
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
                Keys.onReturnPressed: event => root.returnPressed(event)
                Keys.onEnterPressed: event => root.returnPressed(event)
                Keys.onEscapePressed: event => {
                    if (suggestions.visible)
                        suggestions.dismiss()
                    else if (formatBox.visible)
                        formatBox.close()
                    else if (root.replying)
                        root.buffer.cancelReply()
                    else
                        event.accepted = false
                }

                Keys.onUpPressed: event => {
                    if (suggestions.visible) {
                        suggestions.move(-1)
                        return
                    }
                    if (formatBox.visible && formatBox.keyboard) {
                        formatBox.move(0, -1)
                        return
                    }
                    // Up the lines of the message first
                    if (cursorRectangle.y > positionToRectangle(0).y + 1) {
                        event.accepted = false
                        return
                    }
                    if (root.history.length === 0)
                        return
                    if (root.historyIndex < 0)
                        root.draft = text
                    root.historyIndex = Math.min(root.historyIndex + 1, root.history.length - 1)
                    root.setText(root.history[root.historyIndex])
                    root.resetCompletion()
                }

                Keys.onDownPressed: event => {
                    if (suggestions.visible) {
                        suggestions.move(1)
                        return
                    }
                    if (formatBox.visible && formatBox.keyboard) {
                        formatBox.move(0, 1)
                        return
                    }
                    if (cursorRectangle.y < positionToRectangle(length).y - 1) {
                        event.accepted = false
                        return
                    }
                    if (root.historyIndex < 0)
                        return
                    root.historyIndex -= 1
                    root.setText(root.historyIndex < 0 ? root.draft : root.history[root.historyIndex])
                    root.resetCompletion()
                }

                Keys.onLeftPressed: event => {
                    if (formatBox.visible && formatBox.keyboard)
                        formatBox.move(-1, 0)
                    else
                        event.accepted = false
                }
                Keys.onRightPressed: event => {
                    if (formatBox.visible && formatBox.keyboard)
                        formatBox.move(1, 0)
                    else
                        event.accepted = false
                }
            }
        }

        Row {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            spacing: 2

            // Opens the formatting box
            AbstractButton {
                id: formatButton
                width: 34
                height: 30
                focusPolicy: Qt.NoFocus
                enabled: field.enabled
                onClicked: {
                    if (formatBox.visible) {
                        formatBox.close()
                    } else {
                        root.openFormatting(false)
                        field.forceActiveFocus()
                    }
                }

                ToolTip.visible: hovered && !formatBox.visible
                ToolTip.delay: 600
                ToolTip.text: qsTr("Bold, italic, colors (%1)").arg(Theme.shortcutText("Ctrl+Shift+K"))
                Accessible.name: ToolTip.text

                contentItem: Item {
                    opacity: formatButton.hovered || formatBox.visible ? 1 : 0.55

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: -2
                        text: "A"
                        color: Theme.text
                        font.pixelSize: 16
                        font.bold: true
                    }
                    // The colors
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 5
                        width: 14
                        height: 3
                        radius: 1.5
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: "#ff0000" }
                            GradientStop { position: 0.35; color: "#ffff00" }
                            GradientStop { position: 0.65; color: "#00fc00" }
                            GradientStop { position: 1; color: "#0000fc" }
                        }
                    }
                }
                background: Rectangle {
                    radius: 8
                    color: formatButton.hovered || formatBox.visible ? Theme.hover : "transparent"
                }
            }

            // Opens the emoji box
            AbstractButton {
                id: emojiButton
                width: 34
                height: 30
                focusPolicy: Qt.NoFocus
                onClicked: {
                    formatBox.close()
                    emojiPicker.opened ? emojiPicker.close() : emojiPicker.open()
                }

                ToolTip.visible: hovered && !emojiPicker.visible
                ToolTip.delay: 600
                ToolTip.text: qsTr("Emoji")
                Accessible.name: ToolTip.text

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
    }

    // Who is writing here (IRCv3 typing), under the field
    Item {
        id: typingLine
        objectName: "typingLine"
        readonly property var nicks: root.buffer && AppSettings.view.showTyping ? root.buffer.typing : []
        visible: nicks.length > 0
        x: frame.x + 14
        y: frame.y + frame.height
        width: frame.width - 28
        height: root.height - y

        Row {
            id: typingDots
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3

            Repeater {
                model: 3
                Rectangle {
                    required property int index
                    width: 4
                    height: 4
                    radius: 2
                    color: Theme.textMuted
                    opacity: 0.3
                    // One after the other
                    SequentialAnimation on opacity {
                        running: typingLine.visible
                        loops: Animation.Infinite
                        PauseAnimation { duration: index * 160 }
                        NumberAnimation { to: 1; duration: 320 }
                        NumberAnimation { to: 0.3; duration: 320 }
                        PauseAnimation { duration: (2 - index) * 160 }
                    }
                }
            }
        }
        Text {
            anchors.left: typingDots.right
            anchors.leftMargin: 6
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: root.typingText(typingLine.nicks)
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize - 1
        }
    }

    CompletionPopup {
        id: suggestions
        buffer: root.buffer
        x: frame.x
        y: frame.y - height - 4
        width: Math.min(frame.width, 640)
        onChosen: index => root.acceptSuggestion(index)
    }

    EmojiPicker {
        id: emojiPicker
        x: frame.x + frame.width - width
        y: frame.y - height - 4
        onPicked: emoji => root.insertText(emoji)
        onClosed: root.focusInput()
    }

    FormatPopup {
        id: formatBox
        colors: formatter.palette
        x: frame.x + frame.width - width
        y: frame.y - height - 4
        onStyleChosen: code => root.toggleStyle(code)
        onColorChosen: (fg, bg) => {
            root.setColor(fg, bg)
            formatBox.close()
        }
        onPlainChosen: root.clearFormatting()
    }
}
