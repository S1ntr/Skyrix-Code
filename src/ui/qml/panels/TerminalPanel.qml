import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Terminal: shells in tabs. A shell starts when its tab is first shown
// and keeps running while the panel is hidden or another panel is in front.
Item {
    id: root
    property bool active: false
    // The open session's folder: its sandbox (git worktree), else the project.
    readonly property string projectPath: Sessions.currentRoot
    property int current: 0
    property int serial: 0
    readonly property var palette: [
        Theme.termBlack, Theme.termRed, Theme.termGreen, Theme.termYellow,
        Theme.termBlue, Theme.termMagenta, Theme.termCyan, Theme.termWhite,
        Theme.termBrightBlack, Theme.termBrightRed, Theme.termBrightGreen, Theme.termBrightYellow,
        Theme.termBrightBlue, Theme.termBrightMagenta, Theme.termBrightCyan, Theme.termBrightWhite]

    ListModel { id: tabs }

    // Tabs and "+" for the panel's header (the frame takes this item).
    readonly property Item header: SxPanelTabs {
        emptyTitle: qsTr("Terminal")
        emptyIcon: "terminal"
        addTip: qsTr("New terminal")
        onAddRequested: { root.newTab(); Qt.callLater(root.focusTerminal) }
        model: tabs
        delegate: SxPanelTab {
            id: tabBtn
            required property int index
            required property int number
            readonly property var view: views.itemAt(index)
            iconName: "terminal"
            current: index === root.current
            // A program path as the title (conhost style) becomes the program's name.
            text: {
                const t = view ? view.title : ""
                if (t.length === 0) return qsTr("Terminal %1").arg(number)
                return /\.exe$/i.test(t) ? t.replace(/^.*[\\/]/, "").replace(/\.exe$/i, "") : t
            }
            onClicked: { root.current = index; root.focusTerminal() }
            onCloseRequested: root.closeTab(index)
        }
    }

    function newTab() {
        serial += 1
        tabs.append({ number: serial, folder: projectPath })
        current = tabs.count - 1
    }
    // "Run in terminal" (a command the agent ran): in a tab of its own, so nothing is typed
    // into a program running in the user's shell. Sent once the shell is up.
    function runPending() {
        const cmd = Workspace.pendingTerminalCommand
        if (cmd.length === 0) return
        Workspace.pendingTerminalCommand = ""
        newTab()
        Qt.callLater(() => { const v = views.itemAt(current); if (v) { v.sendText(cmd + "\r"); v.forceActiveFocus() } })
    }
    Connections {
        target: Workspace
        function onTerminalRunRequested() { root.runPending() }
    }
    function closeTab(i) {
        tabs.remove(i)
        if (current >= tabs.count) current = tabs.count - 1
    }
    // A command waiting to run gets the first tab; otherwise an empty shell.
    onActiveChanged: if (active && tabs.count === 0) { if (Workspace.pendingTerminalCommand.length > 0) runPending(); else newTab() }
    Component.onCompleted: {
        if (Workspace.pendingTerminalCommand.length > 0) runPending()
        else if (active && tabs.count === 0) newTab()
    }
    function focusTerminal() {
        const v = views.itemAt(current)
        if (v) v.forceActiveFocus()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: tabs.count > 0

        // The shells: all alive, one shown.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Rectangle { anchors.fill: parent; color: Theme.bgApp }
            Repeater {
                id: views
                model: tabs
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
                    visible: index === root.current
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
                    onVisibleChanged: if (visible && root.active) forceActiveFocus()
                    onActiveChanged: if (active) forceActiveFocus()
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
        // itemAt() is not reactive: count and current make it re-evaluate.
        readonly property var view: views.count > root.current && root.current >= 0 ? views.itemAt(root.current) : null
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
        visible: open && tabs.count > 0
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
        visible: tabs.count === 0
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
            const v = views.itemAt(0)
            if (v) v.sendText("Write-Host 'red' -ForegroundColor Red -NoNewline; Write-Host ' green' -ForegroundColor Green -NoNewline; Write-Host ' blue' -BackgroundColor Blue; 1..4 | % { \"line $_ é漢\" }" + String.fromCharCode(13))
        }
    }
}
