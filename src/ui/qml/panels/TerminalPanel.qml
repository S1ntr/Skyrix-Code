import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Terminal: shells in tabs. A shell starts when its tab is first shown
// and keeps running while the panel is hidden or another panel is in front.
Item {
    id: root
    property bool active: false
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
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
    function closeTab(i) {
        tabs.remove(i)
        if (current >= tabs.count) current = tabs.count - 1
    }
    onActiveChanged: if (active && tabs.count === 0) newTab()
    Component.onCompleted: if (active && tabs.count === 0) newTab()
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
                    fontPixelSize: Theme.fontSizeMd
                    foreground: Theme.textPrimary
                    background: Theme.bgApp
                    cursorColor: Theme.textPrimary
                    selectionColor: Theme.termSelection
                    palette: root.palette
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
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Restart shell"); iconName: "refresh"; onTriggered: menu.view.restart() }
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
