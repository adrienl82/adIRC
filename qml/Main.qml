// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

ApplicationWindow {
    id: window

    width: 1200
    height: 780
    minimumWidth: 760
    minimumHeight: 440
    visible: true
    color: Theme.bg
    title: Client.currentBuffer ? Client.currentBuffer.name + " — adIRC" : "adIRC"

    font.pixelSize: Theme.fontSize

    palette {
        window: Theme.bg
        windowText: Theme.text
        base: Theme.surface
        alternateBase: Theme.panel
        text: Theme.text
        button: Theme.surface
        buttonText: Theme.text
        highlight: Theme.accent
        highlightedText: Theme.accentText
        placeholderText: Theme.textMuted
        mid: Theme.border
        light: Theme.hover
        dark: Theme.sidebar
        toolTipBase: Theme.surface
        toolTipText: Theme.text
    }

    // Display preferences, kept between sessions
    Settings {
        id: viewSettings
        location: Client.settingsUrl
        category: "view"
        property string bufferList: "sidebar" // "sidebar" or "tabs"
        property bool showNickList: true
        property int nickColumnWidth: 150
    }

    readonly property bool tabsLayout: viewSettings.bufferList === "tabs"
    readonly property Buffer current: Client.currentBuffer
    readonly property IrcSession currentSession: current ? current.session : null
    property bool searchOpen: false

    function openSearch(scope) {
        Client.logSearch.scope = scope
        searchOpen = true
        searchPanel.focusSearch()
    }

    function closeSearch() {
        searchOpen = false
        inputBar.focusInput()
    }

    function joinChannel() {
        inputBar.prefill("/join #")
    }

    function confirmRemove(session) {
        if (!session)
            return
        confirmDialog.ask(qsTr("Remove %1?").arg(session.name),
                          qsTr("You will be disconnected from %1 and its settings will be deleted. Its logs are kept.")
                              .arg(session.name),
                          qsTr("Remove"),
                          () => Client.removeServer(session))
    }

    function popupOpen() {
        return connectDialog.visible || serverDialog.visible || switcher.visible || confirmDialog.visible
               || aboutDialog.visible || bufferMenu.visible
    }

    menuBar: AppMenuBar {
        AppMenu {
            title: qsTr("adIRC")
            AppAction {
                text: qsTr("Add a server…")
                hint: "Ctrl+N"
                onTriggered: connectDialog.open()
            }
            AppAction {
                text: qsTr("Servers and channels…")
                hint: "Ctrl+,"
                onTriggered: serverDialog.openFor(window.currentSession)
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Quit")
                hint: "Ctrl+Q"
                onTriggered: Qt.quit()
            }
        }

        AppMenu {
            title: qsTr("Server")
            AppAction {
                enabled: window.currentSession !== null
                text: window.currentSession && window.currentSession.state !== 0 ? qsTr("Disconnect") : qsTr("Connect")
                onTriggered: window.currentSession.state !== 0 ? Client.disconnectServer(window.currentSession)
                                                               : Client.connectServer(window.currentSession)
            }
            AppAction {
                enabled: window.currentSession !== null
                text: qsTr("Reconnect")
                onTriggered: Client.reconnectServer(window.currentSession)
            }
            AppMenuSeparator {}
            AppAction {
                enabled: window.currentSession !== null && window.currentSession.connected
                text: qsTr("Join a channel…")
                hint: "Ctrl+J"
                onTriggered: window.joinChannel()
            }
            AppAction {
                enabled: window.currentSession !== null
                text: qsTr("Edit this server…")
                onTriggered: serverDialog.openFor(window.currentSession)
            }
            AppMenuSeparator {}
            AppAction {
                enabled: window.currentSession !== null
                danger: true
                text: qsTr("Remove this server…")
                onTriggered: window.confirmRemove(window.currentSession)
            }
        }

        AppMenu {
            title: qsTr("View")
            AppAction {
                text: qsTr("Channel list on the left")
                checkable: true
                checked: !window.tabsLayout
                onTriggered: {
                    viewSettings.bufferList = "sidebar"
                    checked = Qt.binding(() => !window.tabsLayout)
                }
            }
            AppAction {
                text: qsTr("Tabs at the bottom")
                checkable: true
                checked: window.tabsLayout
                onTriggered: {
                    viewSettings.bufferList = "tabs"
                    checked = Qt.binding(() => window.tabsLayout)
                }
            }
            AppMenuSeparator {}
            AppAction {
                enabled: !window.tabsLayout
                text: qsTr("Expand all servers")
                onTriggered: Client.setAllCollapsed(false)
            }
            AppAction {
                enabled: !window.tabsLayout
                text: qsTr("Collapse all servers")
                onTriggered: Client.setAllCollapsed(true)
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Channel members")
                checkable: true
                checked: viewSettings.showNickList
                onTriggered: {
                    viewSettings.showNickList = checked
                    checked = Qt.binding(() => viewSettings.showNickList)
                }
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Search this buffer")
                hint: "Ctrl+F"
                onTriggered: window.openSearch(LogSearch.ThisBuffer)
            }
            AppAction {
                text: qsTr("Search all the logs")
                hint: "Ctrl+Shift+F"
                onTriggered: window.openSearch(LogSearch.AllNetworks)
            }
            AppAction {
                text: qsTr("Jump to…")
                hint: "Ctrl+K"
                onTriggered: switcher.open()
            }
        }

        AppMenu {
            title: qsTr("Help")
            AppAction {
                enabled: window.current !== null
                text: qsTr("Commands and shortcuts")
                onTriggered: Client.sendInput("/help")
            }
            AppAction {
                text: qsTr("About adIRC")
                onTriggered: aboutDialog.open()
            }
        }
    }

    Shortcut { sequence: "Ctrl+K"; onActivated: switcher.open() }
    Shortcut { sequences: ["Alt+Down", "Ctrl+Tab"]; onActivated: Client.selectRelative(1, !window.tabsLayout) }
    Shortcut { sequences: ["Alt+Up", "Ctrl+Shift+Tab"]; onActivated: Client.selectRelative(-1, !window.tabsLayout) }
    Shortcut { sequence: "Alt+A"; onActivated: Client.selectNextUnread() }
    Shortcut { sequence: "Ctrl+N"; onActivated: connectDialog.open() }
    Shortcut { sequence: "Ctrl+,"; onActivated: serverDialog.openFor(window.currentSession) }
    Shortcut { sequence: "Ctrl+J"; enabled: window.currentSession !== null; onActivated: window.joinChannel() }
    Shortcut { sequence: "Ctrl+F"; onActivated: window.openSearch(LogSearch.ThisBuffer) }
    Shortcut { sequence: "Ctrl+Shift+F"; onActivated: window.openSearch(LogSearch.AllNetworks) }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut {
        sequence: "Ctrl+W"
        onActivated: if (Client.currentBuffer && Client.currentBuffer.type !== Buffer.Server)
                         Client.closeBuffer(Client.currentBuffer)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            handle: Item {
                implicitWidth: 5
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: Theme.border
                }
            }

            Sidebar {
                visible: !window.tabsLayout
                SplitView.preferredWidth: 240
                SplitView.minimumWidth: 170
                SplitView.maximumWidth: 420
                onAddServerRequested: connectDialog.open()
                onContextMenuRequested: buffer => bufferMenu.show(buffer)
            }

            ColumnLayout {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 320
                spacing: 0

                TopicBar {
                    Layout.fillWidth: true
                    buffer: Client.currentBuffer
                    nickListShown: viewSettings.showNickList && !window.searchOpen
                    searchShown: window.searchOpen
                    onToggleNickList: {
                        if (window.searchOpen) {
                            window.closeSearch()
                            viewSettings.showNickList = true
                        } else {
                            viewSettings.showNickList = !viewSettings.showNickList
                        }
                    }
                    onSearchRequested: window.searchOpen ? window.closeSearch()
                                                         : window.openSearch(LogSearch.ThisBuffer)
                }

                MessageView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    buffer: Client.currentBuffer
                    nickColumn: viewSettings.nickColumnWidth
                    onAddServerRequested: connectDialog.open()
                    onNickColumnResized: columnWidth => viewSettings.nickColumnWidth = columnWidth
                }

                InputBar {
                    id: inputBar
                    Layout.fillWidth: true
                    buffer: Client.currentBuffer
                }
            }

            NickList {
                visible: window.current !== null && window.current.type === Buffer.Channel
                         && viewSettings.showNickList && !window.searchOpen
                SplitView.preferredWidth: 200
                SplitView.minimumWidth: 130
                SplitView.maximumWidth: 360
                buffer: Client.currentBuffer
                onQueryRequested: nick => Client.openQuery(nick)
            }

            SearchPanel {
                id: searchPanel
                visible: window.searchOpen
                SplitView.preferredWidth: 380
                SplitView.minimumWidth: 280
                SplitView.maximumWidth: 680
                onCloseRequested: window.closeSearch()
            }
        }

        BufferTabs {
            visible: window.tabsLayout
            Layout.fillWidth: true
            onContextMenuRequested: buffer => bufferMenu.show(buffer)
        }
    }

    BufferMenu {
        id: bufferMenu
        foldable: !window.tabsLayout
        onEditServerRequested: session => serverDialog.openFor(session)
        onRemoveServerRequested: session => window.confirmRemove(session)
        onJoinRequested: buffer => {
            Client.currentBuffer = buffer
            window.joinChannel()
        }
        onSearchRequested: buffer => {
            Client.currentBuffer = buffer
            window.openSearch(LogSearch.ThisBuffer)
        }
    }

    ConnectDialog {
        id: connectDialog
        onServerAdded: session => {
            if (serverDialog.visible)
                serverDialog.select(session)
        }
    }

    ServerDialog {
        id: serverDialog
        onAddServerRequested: connectDialog.open()
        onRemoveServerRequested: session => window.confirmRemove(session)
    }

    QuickSwitcher { id: switcher }
    ConfirmDialog { id: confirmDialog }
    AboutDialog { id: aboutDialog }

    Connections {
        target: Client
        function onCurrentBufferChanged() {
            if (!window.popupOpen() && !searchPanel.searchFocused)
                inputBar.focusInput()
        }
    }

    Component.onCompleted: {
        if (Client.sessionCount === 0)
            connectDialog.open()
        else
            inputBar.focusInput()
    }
}
