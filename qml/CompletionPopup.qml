// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc
import "emoji.js" as EmojiData

// Suggestions above the input bar while typing: the commands after "/", then
// their arguments (channels, members and what is known about them, modes),
// members after "@" and emoji after ":" and two letters. It never takes the
// focus: the input bar passes it the keys (InputBar.qml).
Popup {
    id: popup

    property Buffer buffer
    property string heading: ""
    // { label, hint, detail, insert, suffix, final, icon, iconColor, color, emoji, dim }
    // final: the word is complete once it reads `insert` (Enter then sends)
    property var items: []
    property int selected: 0
    property bool icons: false
    // The word being completed: the text from `start` to `end`
    property int start: 0
    property int end: 0
    property string token: ""
    // Escape closes the list until the word changes
    property string dismissed: ""

    signal chosen(int index)

    // adIRC's commands
    readonly property var builtinCommands: [
        { name: "alias", usage: qsTr("[name] [command]"), text: qsTr("List, show or make a personal command"),
          args: [] },
        { name: "away", usage: qsTr("[message]"), text: qsTr("Mark yourself as away"), args: [] },
        { name: "say", usage: qsTr("<text>"), text: qsTr("Send a text as it is, even one beginning with /"),
          args: [], required: true },
        { name: "unalias", usage: qsTr("<name>"), text: qsTr("Remove a personal command"), args: [], required: true },
        { name: "back", usage: "", text: qsTr("Come back from being away"), args: [] },
        { name: "channel", usage: qsTr("[#channel]"), text: qsTr("The settings of a channel: topic, modes, bans"),
          args: ["channel"] },
        { name: "clear", usage: "", text: qsTr("Clear this window"), args: [] },
        { name: "close", usage: "", text: qsTr("Close this window"), args: [] },
        { name: "ctcp", usage: qsTr("<nick> <request>"), text: qsTr("Ask someone's client: VERSION, PING, TIME…"),
          args: ["target", "ctcp"], required: true },
        { name: "dcc", usage: qsTr("send <nick> [file] | chat <nick>"),
          text: qsTr("Send a file, or chat directly; alone: the transfers"), args: ["dcc", "nick"] },
        { name: "deop", usage: qsTr("<nick>…"), text: qsTr("Remove operator status (-o)"), args: ["nick*"], required: true },
        { name: "devoice", usage: qsTr("<nick>…"), text: qsTr("Remove voice (-v)"), args: ["nick*"], required: true },
        { name: "friends", usage: "", text: qsTr("Your friends, and the networks where they are online"),
          args: [] },
        { name: "help", usage: "", text: qsTr("Commands and shortcuts"), args: [] },
        { name: "ignore", usage: qsTr("[nick|mask] [channel|private|notice|ctcp|invite|dcc]…"),
          text: qsTr("Hide someone's messages; alone: the ignore list"), args: ["nick", "ignoretype*"] },
        { name: "invite", usage: qsTr("<nick> [#channel]"), text: qsTr("Invite someone to a channel"),
          args: ["nick", "channel"], required: true },
        { name: "join", usage: qsTr("<#channel> [key]"), text: qsTr("Join a channel"), args: ["channel"], required: true,
          aliases: ["j"] },
        { name: "kick", usage: qsTr("<nick> [reason]"), text: qsTr("Remove someone from the channel"), args: ["nick"],
          required: true },
        { name: "list", usage: qsTr("[filter]"), text: qsTr("Browse the channels of the network"), args: [] },
        { name: "me", usage: qsTr("<action>"), text: qsTr("Say what you are doing, e.g. /me waves"), args: [], required: true },
        { name: "mode", usage: qsTr("[target] <modes> [parameters]"), text: qsTr("Change the modes of a channel or a person"),
          args: ["mode*"], required: true },
        { name: "motd", usage: "", text: qsTr("The message of the day of the server"), args: [] },
        { name: "msg", usage: qsTr("<target> <message>"), text: qsTr("Send a private message"), args: ["target"],
          required: true },
        { name: "names", usage: qsTr("[#channel]"), text: qsTr("List the members of a channel"), args: ["channel"] },
        { name: "nick", usage: qsTr("<nickname>"), text: qsTr("Change your nickname"), args: [], required: true },
        { name: "notice", usage: qsTr("<target> <message>"), text: qsTr("Send a notice"), args: ["target"], required: true },
        { name: "notify", usage: qsTr("[nick]…"),
          text: qsTr("Add a friend: adIRC tells you when they come online; alone: your friends"), args: ["nick*"] },
        { name: "op", usage: qsTr("<nick>…"), text: qsTr("Make operator (+o)"), args: ["nick*"], required: true },
        { name: "part", usage: qsTr("[#channel] [reason]"), text: qsTr("Leave a channel"), args: ["channel"],
          aliases: ["leave"] },
        { name: "query", usage: qsTr("<nick> [message]"), text: qsTr("Open a private conversation"), args: ["nick"],
          required: true, aliases: ["q"] },
        { name: "quit", usage: qsTr("[message]"), text: qsTr("Disconnect from the server"), args: [],
          aliases: ["disconnect"] },
        { name: "quote", usage: qsTr("<line>"), text: qsTr("Send a line to the server as it is"), args: [], required: true,
          aliases: ["raw"] },
        { name: "reconnect", usage: "", text: qsTr("Connect to the server again"), args: [],
          aliases: ["connect", "server"] },
        { name: "scripts", usage: qsTr("[reload]"), text: qsTr("The scripts, their commands and errors; reload: load them again"),
          args: ["scripts"] },
        { name: "topic", usage: qsTr("[#channel] [new topic]"), text: qsTr("Show or change the topic"), args: ["channel"] },
        { name: "unignore", usage: qsTr("<nick|mask>"), text: qsTr("Stop ignoring someone"), args: ["ignored"],
          required: true },
        { name: "unnotify", usage: qsTr("<nick>…"), text: qsTr("Remove a friend"), args: ["friend*"], required: true },
        { name: "voice", usage: qsTr("<nick>…"), text: qsTr("Give voice (+v)"), args: ["nick*"], required: true },
        { name: "who", usage: qsTr("<mask>"), text: qsTr("Look for people"), args: ["target"], required: true },
        { name: "whois", usage: qsTr("<nick>"), text: qsTr("Who is it?"), args: ["nick"], required: true, aliases: ["wi"] },
    ]
    // With those that the scripts add (Client.scripts), by name
    readonly property var commands: builtinCommands.concat(Array.from(Client.scripts.commands, c => ({
            name: c.name, usage: c.usage, args: [], required: c.usage.startsWith("<"),
            text: c.text.length > 0 ? c.text : qsTr("A command of %1").arg(c.script) })))
        // And the personal commands (/alias)
        .concat(Array.from(Client.aliases, a => ({ name: a.name, usage: "", args: [],
            text: qsTr("Personal command: %1").arg(a.expansion) })))
        .sort((a, b) => a.name < b.name ? -1 : a.name > b.name ? 1 : 0)

    function refresh(text, cursor) {
        // A word stops at the formatting markers (␂ bold, ␃ color...)
        const before = text.substring(0, cursor)
        const wordStart = before.search(/[^\s\u2402-\u2404\u240f\u2411\u2416\u241d-\u241f]*$/)
        const word = before.substring(wordStart)
        const wordEnd = cursor + text.substring(cursor).search(/[\s\u2402-\u2404\u240f\u2411\u2416\u241d-\u241f]|$/)
        let found = { heading: "", items: [] }
        if (buffer) {
            if (text.startsWith("/") && !text.startsWith("//")) {
                if (wordStart === 0) {
                    found = { heading: qsTr("Commands"), items: commandItems(word.substring(1).toLowerCase()) }
                } else {
                    const spec = commandFor(text.substring(1).split(/\s/, 1)[0].toLowerCase())
                    if (spec) {
                        const words = text.substring(0, wordStart).trim().split(/\s+/)
                        found = argumentItems(spec, words.length - 1, word, words[words.length - 1])
                    }
                }
            } else if (/^@[^\s@]*$/.test(word) && buffer.type !== Buffer.Server) {
                found = { heading: qsTr("Members"), items: memberItems(word.substring(1), wordStart === 0 ? ": " : " ") }
            } else if (/^:[a-z0-9_+-]{2,}$/i.test(word)) {
                found = { heading: qsTr("Emoji"), items: emojiItems(word.substring(1).toLowerCase().replace(/_/g, " ")) }
            }
        }

        const key = wordStart + ":" + word
        if (key !== dismissed)
            dismissed = ""
        if (found.items.length === 0 || dismissed.length > 0) {
            close()
            return
        }
        const sameWord = visible && wordStart === start && word === token
        heading = found.heading
        items = found.items
        icons = items.some(i => i.icon !== undefined)
        selected = sameWord ? Math.min(selected, items.length - 1) : 0
        start = wordStart
        end = wordEnd
        token = word
        if (!visible)
            open()
        list.positionViewAtIndex(selected, ListView.Contain)
        if (!sameWord)
            firstTold.restart()
    }

    function move(step) {
        if (items.length === 0)
            return
        selected = (selected + step + items.length) % items.length
        list.positionViewAtIndex(selected, ListView.Contain)
        tellSelected()
    }

    // An item as a screen reader says it
    function spoken(item) {
        return [item.emoji ? item.icon : "", item.label, item.hint || "", item.detail || ""]
               .filter(part => part.length > 0).join(", ")
    }

    // To a screen reader: what Tab or Enter takes (the focus stays in the
    // field)
    function tellSelected() {
        firstTold.stop()
        if (visible && selected >= 0 && selected < items.length)
            contentItem.Accessible.announce(spoken(items[selected]))
    }

    Timer {
        id: firstTold
        interval: 500
        onTriggered: popup.tellSelected()
    }

    function dismiss() {
        dismissed = start + ":" + token
        close()
    }

    function commandFor(name) {
        return commands.find(c => c.name === name || (c.aliases || []).indexOf(name) >= 0)
    }

    function commandItems(typed) {
        const out = []
        for (const c of commands) {
            if (!c.name.startsWith(typed) && (c.aliases || []).indexOf(typed) < 0)
                continue
            out.push({ label: "/" + c.name, hint: c.usage, detail: c.text, insert: "/" + c.name, suffix: " ",
                       final: !c.required })
        }
        return out
    }

    function isChannelName(word) { return /^[#&]/.test(word) }

    // The argument `index` of a command; `previous` is the word before it
    function argumentItems(spec, index, word, previous) {
        let kind = index < spec.args.length ? spec.args[index] : ""
        const last = spec.args.length > 0 ? spec.args[spec.args.length - 1] : ""
        if (kind.length === 0 && last.endsWith("*"))
            kind = last
        kind = kind.replace("*", "")

        const channels = () => ({ heading: qsTr("Channels"), items: channelItems(word) })
        const members = () => ({ heading: qsTr("Members"), items: memberItems(word, " ") })
        const modes = w => ({ heading: qsTr("Modes"), items: modeItems(w) })
        switch (kind) {
        case "channel":
            return channels()
        case "nick":
            return members()
        case "target":
            return isChannelName(word) ? channels() : members()
        case "ctcp":
            return { heading: qsTr("Requests"), items: ctcpItems(word) }
        case "dcc":
            return { heading: qsTr("DCC"), items: dccItems(word) }
        case "ignoretype":
            return { heading: qsTr("What to ignore (all of it if none)"), items: ignoreTypeItems(word) }
        case "ignored":
            return { heading: qsTr("Ignored"), items: ignoredItems(word) }
        case "scripts":
            return { heading: qsTr("Scripts"), items: scriptsItems(word) }
        case "friend":
            return { heading: qsTr("Friends"), items: friendItems(word) }
        case "mode":
            // /mode [#channel] +o nick, /mode +b mask, /mode nick +i
            if (/^[+-]/.test(word))
                return modes(word)
            if (index === 0 && isChannelName(word))
                return channels()
            if (word.length === 0 && (index === 0 ? buffer.type === Buffer.Channel : isChannelName(previous)))
                return modes("+")
            return members()
        }
        return { heading: "", items: [] }
    }

    function channelItems(word) {
        const typed = word.toLowerCase()
        const out = []
        for (const r of Client.searchBuffers("")) {
            if (r.type !== Buffer.Channel || r.buffer.session !== buffer.session)
                continue
            const name = r.name.toLowerCase()
            if (!name.startsWith(typed) && !name.substring(1).startsWith(typed))
                continue
            out.push({ label: r.name, hint: r.buffer.active ? "" : qsTr("not joined"), detail: r.buffer.topicText,
                       insert: r.name, suffix: " ", final: true })
        }
        return out
    }

    // Members of the channel, by rank, then the people of private conversations
    function memberItems(typed, suffix) {
        const out = []
        const seen = {}
        const add = item => {
            const key = item.insert.toLowerCase()
            if (!seen[key]) {
                seen[key] = true
                out.push(item)
            }
        }
        if (buffer.type === Buffer.Channel) {
            for (const m of buffer.users.matching(typed, 40)) {
                const details = []
                if (m.realName)
                    details.push(m.realName)
                if (m.account)
                    details.push(qsTr("account %1").arg(m.account))
                if (m.away)
                    details.push(m.awayMessage ? qsTr("away: %1").arg(m.awayMessage) : qsTr("away"))
                add({ label: m.nick, color: AppSettings.nickColor(m.nickColor), icon: m.prefix, iconColor: Theme.prefixColor(m.prefix),
                      hint: m.ident && m.host ? m.ident + "@" + m.host : "", detail: details.join(" · "),
                      insert: m.nick, suffix: suffix, final: true, dim: m.away })
            }
        }
        const lower = typed.toLowerCase()
        for (const r of Client.searchBuffers("")) {
            if (r.type === Buffer.Query && !r.buffer.directChat && r.buffer.session === buffer.session
                    && r.name.toLowerCase().startsWith(lower))
                add({ label: r.name, icon: "", hint: "", detail: qsTr("private conversation"), insert: r.name,
                      suffix: suffix, final: true })
        }
        return out
    }

    function modeItems(word) {
        const sign = word.charAt(0) === "-" ? "-" : "+"
        const typed = word.substring(1)
        if (typed.length > 1)
            return []
        const params = { nick: qsTr("<nick>"), mask: qsTr("<mask>"), value: qsTr("<value>") }
        const out = []
        for (const o of buffer.session.modeOptions()) {
            if (typed.length > 0 && o.mode !== typed)
                continue
            out.push({ label: sign + o.mode, icon: o.symbol, iconColor: Theme.prefixColor(o.symbol),
                       hint: params[o.param] || "", detail: o.description, insert: sign + o.mode, suffix: " ",
                       final: o.param.length === 0 })
        }
        return out
    }

    function ctcpItems(word) {
        const typed = word.toUpperCase()
        return [["VERSION", qsTr("Their IRC client and its version")],
                ["PING", qsTr("How long their answer takes")],
                ["TIME", qsTr("Their local time")],
                ["CLIENTINFO", qsTr("The requests their client answers")]]
            .filter(c => c[0].startsWith(typed))
            .map(c => ({ label: c[0], hint: "", detail: c[1], insert: c[0], suffix: "", final: true }))
    }

    function scriptsItems(word) {
        return [["reload", qsTr("Load the scripts again, after a change")]]
            .filter(c => c[0].startsWith(word.toLowerCase()))
            .map(c => ({ label: c[0], hint: "", detail: c[1], insert: c[0], suffix: "", final: true }))
    }

    function dccItems(word) {
        const typed = word.toLowerCase()
        return [["send", qsTr("Send a file to someone (chosen next if not given)")],
                ["chat", qsTr("Chat with someone directly, not through the server")]]
            .filter(c => c[0].startsWith(typed))
            .map(c => ({ label: c[0], hint: qsTr("<nick>"), detail: c[1], insert: c[0], suffix: " ", final: false }))
    }

    function ignoreTypeItems(word) {
        const typed = word.toLowerCase()
        return [["channel", qsTr("Their messages in channels")],
                ["private", qsTr("Their private messages")],
                ["notice", qsTr("Their notices")],
                ["ctcp", qsTr("Their CTCP requests, not answered either")],
                ["invite", qsTr("Their invitations")],
                ["dcc", qsTr("Their offers of files and chats (DCC)")]]
            .filter(t => t[0].startsWith(typed))
            .map(t => ({ label: t[0], hint: "", detail: t[1], insert: t[0], suffix: " ", final: true }))
    }

    function ignoredItems(word) {
        const typed = word.toLowerCase()
        return buffer.session.ignoreEntries()
            .filter(e => e.mask.toLowerCase().startsWith(typed))
            .map(e => ({ label: e.mask, hint: "", detail: e.types, insert: e.mask, suffix: "", final: true }))
    }

    function friendItems(word) {
        const typed = word.toLowerCase()
        return Client.friends
            .filter(nick => nick.toLowerCase().startsWith(typed))
            .map(nick => ({ label: nick, hint: "", detail: "", insert: nick, suffix: " ", final: true }))
    }

    // Names that start with the words typed first, then names that contain them
    function emojiItems(typed) {
        const first = []
        const then = []
        const flags = Qt.platform.os !== "windows" // Windows' emoji font draws none
        for (const group of EmojiData.groups) {
            for (const item of group.items) {
                if (!flags && item.length > 2)
                    continue
                const name = item[1].toLowerCase()
                if (name.startsWith(typed))
                    first.push(item)
                else if (name.indexOf(" " + typed) >= 0)
                    then.push(item)
            }
        }
        return first.concat(then).slice(0, 40).map(item => ({
            label: item[1], icon: item[0], emoji: true, hint: "", detail: "", insert: item[0], suffix: " ",
            final: true }))
    }

    padding: 6
    focus: false
    closePolicy: Popup.CloseOnPressOutsideParent

    background: Rectangle {
        color: Theme.surface
        radius: 10
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 2

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.topMargin: 2
            Layout.bottomMargin: 2
            text: popup.heading
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize - 1
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
            font.capitalization: Font.AllUppercase
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(count, 8) * 30
            clip: true
            model: popup.items
            currentIndex: popup.selected
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: ItemDelegate {
                id: row

                required property var modelData
                required property int index

                width: ListView.view.width
                height: 30
                leftPadding: 8
                rightPadding: 12
                focusPolicy: Qt.NoFocus
                Accessible.name: popup.spoken(modelData)
                onClicked: popup.chosen(index)

                background: Rectangle {
                    radius: 6
                    color: row.index === popup.selected ? Theme.selection
                         : row.hovered ? Theme.hover : "transparent"
                }

                contentItem: RowLayout {
                    spacing: 8

                    Label {
                        visible: popup.icons
                        Layout.preferredWidth: row.modelData.emoji ? 22 : 12
                        text: row.modelData.icon || ""
                        color: row.modelData.iconColor || Theme.textMuted
                        font.family: row.modelData.emoji ? Theme.emojiFamily : Qt.application.font.family
                        font.pixelSize: row.modelData.emoji ? 18 : Theme.fontSize
                        font.weight: Font.Bold
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Label {
                        Layout.maximumWidth: row.availableWidth * 0.45
                        text: row.modelData.label
                        color: row.modelData.color || Theme.text
                        opacity: row.modelData.dim ? 0.6 : 1
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: text.length > 0
                        Layout.maximumWidth: row.availableWidth * 0.4
                        text: row.modelData.hint || ""
                        color: Theme.textMuted
                        font.pixelSize: Theme.smallFontSize
                        elide: Text.ElideMiddle
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.detail || ""
                        color: Theme.textSecondary
                        font.pixelSize: Theme.smallFontSize
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
