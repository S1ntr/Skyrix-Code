import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Terminal: shells in tabs, each session its own (TerminalGroup below). A shell
// starts when its tab is first shown and keeps running while the panel is hidden, another
// panel is in front or another session shows; coming back shows the session's tabs as left.
Item {
    id: root
    property bool active: false
    // The shown session's folder: its sandbox (git worktree), else the project.
    readonly property string projectPath: Workspace.panelRoot
    readonly property var palette: [
        Theme.termBlack, Theme.termRed, Theme.termGreen, Theme.termYellow,
        Theme.termBlue, Theme.termMagenta, Theme.termCyan, Theme.termWhite,
        Theme.termBrightBlack, Theme.termBrightRed, Theme.termBrightGreen, Theme.termBrightYellow,
        Theme.termBrightBlue, Theme.termBrightMagenta, Theme.termBrightCyan, Theme.termBrightWhite]

    // The sessions' terminals, made the first time a session shows its terminal panel.
    ListModel { id: sessionKeys }
    function groupFor(key, make) {
        for (let i = 0; i < groups.count; ++i) {
            const g = groups.itemAt(i)
            if (g && g.key === key) return g
        }
        if (!make) return null
        sessionKeys.append({ key: key })
        return groups.itemAt(groups.count - 1)
    }
    function indexOfKey(key) {
        for (let i = 0; i < sessionKeys.count; ++i)
            if (sessionKeys.get(i).key === key) return i
        return -1
    }
    // The session whose terminals show. Set in one place (showSession), so a shell that
    // comes on screen because the session changed does not take the keyboard (`quiet`).
    property string shownKey: ""
    property bool quiet: false
    // groups.count: itemAt() is not reactive.
    readonly property Item shown: groups.count >= 0 ? groupFor(shownKey, false) : null
    readonly property var tabs: shown ? shown.tabs : null
    readonly property int current: shown ? shown.current : -1
    readonly property int tabCount: shown ? shown.tabs.count : 0
    readonly property int viewCount: shown ? shown.viewCount : 0
    function viewAt(i) { return shown ? shown.viewAt(i) : null }

    Connections {
        target: Workspace
        function onPanelSessionChanged() { root.showSession() }
        function onPanelSessionRenamed(from, to) {
            const i = root.indexOfKey(from)
            if (i >= 0 && root.indexOfKey(to) < 0) sessionKeys.setProperty(i, "key", to)
            if (root.shownKey === from) { root.quiet = true; root.shownKey = to; root.quiet = false }
        }
        // A deleted session's shells end.
        function onPanelSessionClosed(session) {
            const i = root.indexOfKey(session)
            if (i >= 0) sessionKeys.remove(i)
        }
    }
    // A session shown with the panel open gets a shell the first time (as the panel does
    // when opened); one whose shells were all closed stays so.
    function showSession() {
        if (shownKey === Workspace.panelSession) return
        quiet = true
        shownKey = Workspace.panelSession
        if (active) {
            const g = groupFor(shownKey, true)
            if (g && !g.started && Workspace.pendingTerminalCommand.length === 0) newTab()
        }
        quiet = false
    }

    // Tabs and "+" for the panel's header (the frame takes this item): the shown session's.
    readonly property Item header: SxPanelTabs {
        emptyTitle: qsTr("Terminal")
        emptyIcon: "terminal"
        addTip: qsTr("New terminal")
        onAddRequested: { root.newTab(); Qt.callLater(root.focusTerminal) }
        model: root.tabs
        delegate: SxPanelTab {
            id: tabBtn
            required property int index
            required property int number
            // viewCount: itemAt() is not reactive, the count makes it re-evaluate.
            readonly property var view: root.viewCount > index ? root.viewAt(index) : null
            iconName: "terminal"
            current: index === root.current
            // A program path as the title (conhost style) becomes the program's name.
            text: {
                const t = view ? view.title : ""
                if (t.length === 0) return qsTr("Terminal %1").arg(number)
                return /\.exe$/i.test(t) ? t.replace(/^.*[\\/]/, "").replace(/\.exe$/i, "") : t
            }
            onClicked: { if (root.shown) root.shown.current = index; root.focusTerminal() }
            onCloseRequested: root.closeTab(index)
        }
    }

    function newTab() {
        const g = groupFor(shownKey, true)
        if (!g) return
        g.started = true
        g.serial += 1
        g.tabs.append({ number: g.serial, folder: projectPath })
        g.current = g.tabs.count - 1
    }
    // "Run in terminal" (a command the agent ran): in a tab of its own, so nothing is typed
    // into a program running in the user's shell. Sent once the shell is up.
    function runPending() {
        const cmd = Workspace.pendingTerminalCommand
        if (cmd.length === 0) return
        Workspace.pendingTerminalCommand = ""
        newTab()
        Qt.callLater(() => { const v = root.viewAt(root.current); if (v) { v.sendText(cmd + "\r"); v.forceActiveFocus() } })
    }
    Connections {
        target: Workspace
        function onTerminalRunRequested() { root.runPending() }
    }
    function closeTab(i) {
        const g = shown
        if (!g) return
        g.tabs.remove(i)
        if (g.current >= g.tabs.count) g.current = g.tabs.count - 1
    }
    // A command waiting to run gets the first tab; otherwise an empty shell.
    function startFirst() {
        if (Workspace.pendingTerminalCommand.length > 0) runPending(); else newTab()
    }
    // Shown (opened, or a session shown whose side panel has it): once the session is set.
    onActiveChanged: if (active) Qt.callLater(ensureShell)
    function ensureShell() {
        if (!active) return
        showSession()
        const g = groupFor(shownKey, true)
        if (g && g.tabs.count === 0) startFirst()
    }
    Component.onCompleted: {
        shownKey = Workspace.panelSession
        if (Workspace.pendingTerminalCommand.length > 0) runPending()
        else if (active) { const g = groupFor(shownKey, true); if (g && g.tabs.count === 0) newTab() }
    }
    function focusTerminal() {
        const v = viewAt(current)
        if (v) v.forceActiveFocus()
    }

    // Each session's shells: all alive, the shown session's current one on screen.
    Repeater {
        id: groups
        model: sessionKeys
        delegate: Item {
            id: group
            required property string key
            property int current: 0
            property int serial: 0
            property bool started: false // has had a shell (closing them all keeps it empty)
            readonly property alias tabs: groupTabs
            readonly property int viewCount: views.count
            function viewAt(i) { return views.count > i && i >= 0 ? views.itemAt(i) : null }
            anchors.fill: parent
            visible: key === root.shownKey && groupTabs.count > 0
            ListModel { id: groupTabs }
            Rectangle { anchors.fill: parent; color: Theme.bgApp }
            Repeater {
                id: views
                model: groupTabs
                delegate: TerminalView {
                    id: term
                    required property int index
                    // Role `folder`, not `cwd`: a required `cwd` would hide TerminalView's own
                    // property and every shell would start in the home folder.
                    required property string folder
                    cwd: folder.length > 0 ? folder : root.projectPath
                    anchors.fill: parent
                    anchors.margins: Theme.spaceMd
                    anchors.topMargin: Theme.spaceXs
                    anchors.rightMargin: Theme.spaceXs
                    visible: index === group.current && group.visible
                    active: visible && root.active
                    fontFamily: Theme.fontMonoResolved
                    foreground: Theme.textPrimary
                    background: Theme.bgApp
                    cursorColor: Theme.textPrimary
                    selectionColor: Theme.termSelection
                    palette: root.palette
                    // Matches in the warning tone (information, not the signal); the
                    // current one stronger. Links in the signal colour.
                    matchColor: Qt.rgba(Theme.warning.r, Theme.warning.g, Theme.warning.b, 0.28)
                    currentMatchColor: Qt.rgba(Theme.warning.r, Theme.warning.g, Theme.warning.b, 0.7)
                    linkColor: Theme.signalStart
                    fontPixelSize: Prefs.terminalFontSize
                    onFileActivated: (path, line) => Workspace.openFile(path, line)
                    onFindRequested: findBar.show()
                    onVisibleChanged: if (visible && root.active && !root.quiet) forceActiveFocus()
                    onActiveChanged: if (active && !root.quiet) forceActiveFocus()
                    onFinished: (code) => {}
                    onContextMenuRequested: (x, y) => { menu.view = term; menu.popup(term, x, y) }
                }
            }
        }
    }

    SxMenu {
        id: menu
        property var view: null
        SxMenuItem { text: qsTr("Copy"); iconName: "copy"; shortcutText: "Ctrl+Shift+C"; enabled: menu.view && menu.view.hasSelection; onTriggered: menu.view.copy() }
        SxMenuItem { text: qsTr("Paste"); iconName: "clipboard"; shortcutText: "Ctrl+V"; onTriggered: menu.view.paste() }
        SxMenuItem { text: qsTr("Select all"); iconName: "file"; shortcutText: "Ctrl+Shift+A"; onTriggered: menu.view.selectAll() }
        SxMenuItem { text: qsTr("Find"); iconName: "search"; shortcutText: "Ctrl+Shift+F"; onTriggered: findBar.show() }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Restart shell"); iconName: "refresh"; onTriggered: menu.view.restart() }
    }

    // Find in the current terminal: floats over its top right corner.
    Rectangle {
        id: findBar
        // itemAt() is not reactive: the count and current make it re-evaluate.
        readonly property var view: root.viewCount > root.current && root.current >= 0 ? root.viewAt(root.current) : null
        property bool open: false
        function show() {
            open = true
            field.forceActiveFocus()
            field.selectAll()
            if (field.text.length > 0 && view) view.find(field.text)
        }
        function hide() {
            open = false
            field.text = ""
            if (view) { view.clearSearch(); view.forceActiveFocus() }
        }
        visible: open && root.tabCount > 0
        z: 5
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: Theme.spaceXs
        anchors.rightMargin: Theme.spaceMd
        width: Math.min(parent.width - 2 * Theme.spaceMd, 340)
        height: Theme.sizeControlMd + 2 * Theme.spaceXxs
        radius: Theme.radiusMd
        color: Theme.bgElevated
        border.width: 1
        border.color: Theme.borderStrong
        onViewChanged: if (open && view) view.find(field.text)

        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.spaceXxs
            anchors.rightMargin: Theme.spaceXs
            spacing: 2
            SxIcon {
                Layout.leftMargin: Theme.spaceSm
                name: "search"
                size: Theme.sizeIconSm
                color: Theme.textMuted
            }
            SxTextField {
                id: field
                objectName: "terminalFind"
                Layout.fillWidth: true
                variant: "plain"
                leftPadding: Theme.spaceSm
                placeholderText: qsTr("Find in terminal")
                font.pixelSize: Theme.fontSizeSm
                onTextChanged: if (findBar.view) { if (text.length > 0) findBar.view.find(text); else findBar.view.clearSearch() }
                Keys.onReturnPressed: (event) => { if (findBar.view) findBar.view.findNext(!(event.modifiers & Qt.ShiftModifier)) }
                Keys.onEnterPressed: (event) => { if (findBar.view) findBar.view.findNext(!(event.modifiers & Qt.ShiftModifier)) }
                Keys.onEscapePressed: findBar.hide()
            }
            SxLabel {
                text: !findBar.view || field.text.length === 0 ? ""
                    : findBar.view.matchCount === 0 ? qsTr("No results")
                    : qsTr("%1 of %2").arg(findBar.view.matchIndex + 1).arg(findBar.view.matchCount)
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.features: { "tnum": 1 }
                rightPadding: Theme.spaceXs
            }
            // Latest output is at the bottom: "up" goes to older matches.
            SxIconButton {
                iconName: "chevron-down"; rotation: 180
                size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Previous (Enter)")
                enabled: findBar.view && findBar.view.matchCount > 0
                opacity: enabled ? 1 : 0.4
                onClicked: findBar.view.findNext(true)
            }
            SxIconButton {
                iconName: "chevron-down"
                size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Next (Shift+Enter)")
                enabled: findBar.view && findBar.view.matchCount > 0
                opacity: enabled ? 1 : 0.4
                onClicked: findBar.view.findNext(false)
            }
            SxIconButton {
                iconName: "x"
                size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Close (Esc)")
                onClicked: findBar.hide()
            }
        }
    }

    // Every terminal was closed.
    Column {
        anchors.centerIn: parent
        visible: root.tabCount === 0
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "terminal"; size: 20; color: Theme.textMuted }
        SxLabel {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            topPadding: Theme.spaceXs
            font.weight: Theme.fontWeightMedium
            text: qsTr("No terminal running")
        }
        SxButton {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("New terminal")
            onClicked: { root.newTab(); Qt.callLater(root.focusTerminal) }
        }
    }

    // Dev hook (--open panel:terminal:demo): colours, a long list and a selection.
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "terminal:demo") demoTimer.start()
        }
    }
    Timer {
        id: demoTimer
        interval: 1800
        onTriggered: {
            const v = root.viewAt(0)
            if (v) v.sendText("Write-Host 'red' -ForegroundColor Red -NoNewline; Write-Host ' green' -ForegroundColor Green -NoNewline; Write-Host ' blue' -BackgroundColor Blue; 1..4 | % { \"line $_ é漢\" }" + String.fromCharCode(13))
        }
    }
}
