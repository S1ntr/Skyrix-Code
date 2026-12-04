import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

ApplicationWindow {
    id: win
    width: 1440
    height: 900
    minimumWidth: 640
    minimumHeight: 480
    visible: true
    title: "Skyrix Code"
    color: Theme.bgApp
    font.family: Theme.fontUiResolved
    font.pixelSize: Theme.fontSizeMd

    // Set from C++ (--theme) for screenshots; empty = persisted value.
    property string startupTheme: ""
    // Set from C++ (--open palette|about) for screenshots.
    property string startupOverlay: ""

    readonly property bool compact: width < Theme.breakpointCompact
    readonly property bool medium: width < Theme.breakpointMedium
    property bool leftVisible: true
    property bool rightVisible: true
    property string rightTab: "browser"
    property string rightBottomTab: "" // lower pane of the side panel, "" = not split

    function toggleLeft() {
        if (compact) leftDrawer.visible ? leftDrawer.close() : leftDrawer.open()
        else leftVisible = !leftVisible
    }
    function toggleRight() {
        if (medium) rightDrawer.visible ? rightDrawer.close() : rightDrawer.open()
        else rightVisible = !rightVisible
    }
    function showRightTab(tab) {
        const open = medium ? rightDrawer.visible : rightVisible
        if (open && (rightTab === tab || rightBottomTab === tab)) {
            toggleRight()
            return
        }
        if (rightBottomTab !== tab) rightTab = tab
        if (medium) rightDrawer.open()
        else rightVisible = true
    }
    // Puts a panel in the upper or lower pane; a panel shown in the other pane swaps.
    function placeRightTab(pane, tab) {
        if (pane === "bottom") {
            if (tab === rightTab) rightTab = rightBottomTab.length > 0 ? rightBottomTab : (tab === "terminal" ? "browser" : "terminal")
            rightBottomTab = tab
        } else {
            if (tab === rightBottomTab) rightBottomTab = rightTab
            rightTab = tab
        }
        if (medium) rightDrawer.open()
        else rightVisible = true
    }
    function splitRight() {
        placeRightTab("bottom", rightTab === "terminal" ? "browser" : "terminal")
    }
    function setTheme(mode) {
        Theme.mode = mode
        LayoutState.setGlobalValue("theme", mode)
    }

    function saveLayout() {
        LayoutState.setValue("leftVisible", leftVisible)
        LayoutState.setValue("rightVisible", rightVisible)
        LayoutState.setValue("rightTab", rightTab)
        LayoutState.setValue("rightBottomTab", rightBottomTab)
        LayoutState.setValue("rightSplit", rightContent.saveState())
        LayoutState.setValue("split", split.saveState())
        LayoutState.sync()
    }

    Component.onCompleted: {
        Theme.mode = startupTheme.length > 0 ? startupTheme : LayoutState.globalValue("theme", "dark")
        leftVisible = LayoutState.boolValue("leftVisible", true)
        rightVisible = LayoutState.boolValue("rightVisible", true)
        rightTab = LayoutState.value("rightTab", "browser")
        rightBottomTab = LayoutState.value("rightBottomTab", "")
        const rs = LayoutState.value("rightSplit")
        if (rs) rightContent.restoreState(rs)
        const s = LayoutState.value("split")
        if (s) split.restoreState(s)
        applyChrome()
        if (startupOverlay === "palette") palette.open()
        else if (startupOverlay === "about") about.open()
        else if (startupOverlay === "settings") settings.openPage("appearance")
        else if (startupOverlay === "statusbar") settings.openPage("statusbar")
        else if (startupOverlay === "statusbar:drag") { settings.openPage("statusbar"); devTimer.start() }
        else if (startupOverlay.indexOf("panel:") === 0) {
            const p = startupOverlay.split(":")
            rightTab = p[1]
            rightBottomTab = p[1] === "split" ? "" : rightBottomTab
            if (p[1] === "split") { rightTab = "files"; rightBottomTab = "editor" }
            if (p[1] === "hidden") rightTab = "files"
            rightVisible = p[1] !== "hidden"
            devTimer.start()
        }
        else if (startupOverlay === "providers") settings.openPage("providers")
        else if (startupOverlay.indexOf("providers:") === 0) { settings.openPage("providers"); devTimer.start() }
        else if (startupOverlay === "statistics") settings.openPage("statistics")
        else if (startupOverlay === "accounts") settings.openPage("subscriptions")
        else if (startupOverlay === "search") settings.openPage("search")
        else if (startupOverlay === "skills") settings.openPage("skills")
        else if (startupOverlay.indexOf("skills:") === 0) { settings.openPage("skills"); devTimer.start() }
        else if (startupOverlay.indexOf("popover:") === 0) devTimer.start()
        else if (startupOverlay.indexOf("send:") === 0 || startupOverlay.indexOf("dialog:") === 0
                 || startupOverlay.indexOf("menu:") === 0) devTimer.start()
        else if (startupOverlay.indexOf("session:") === 0) {
            // session:<id> or session:<id>:<hook> (e.g. session:s-tokens:changes)
            const parts = startupOverlay.substring(8).split(":")
            Workspace.openSession(parts[0])
            if (parts.length > 1) sessionHookTimer.start()
        }
    }
    onClosing: saveLayout()

    // Native title bar follows the theme (Windows: DWM caption colours).
    function applyChrome() {
        WindowChrome.apply(win, Theme.bgSidebar, Theme.textSecondary, Theme.border, Theme.mode !== "light")
    }
    Connections {
        target: Theme
        function onModeChanged() { win.applyChrome() }
    }
    onVisibleChanged: if (visible) applyChrome()

    Connections {
        target: Commands
        function onTriggered(id) {
            switch (id) {
            case "view.toggleLeftSidebar": win.toggleLeft(); break
            case "view.toggleRightPanel": win.toggleRight(); break
            case "view.browser": win.showRightTab("browser"); break
            case "view.terminal": win.showRightTab("terminal"); break
            case "view.files": win.showRightTab("files"); break
            case "view.editor": win.showRightTab("editor"); break
            case "view.splitPanel": win.splitRight(); break
            case "view.session": win.showRightTab("session"); break
            case "theme.dark": win.setTheme("dark"); break
            case "theme.light": win.setTheme("light"); break
            case "theme.highContrast": win.setTheme("highContrast"); break
            case "app.newSession": if (Workspace.currentProject) Workspace.newSession(Workspace.currentProjectId); break
            case "app.settings": settings.openPage("appearance"); break
            case "app.statusBar": settings.openPage("statusbar"); break
            case "help.about": about.open(); break
            }
        }
    }

    Shortcut { sequences: ["Ctrl+K", "Ctrl+Shift+P"]; onActivated: palette.open() }
    Shortcut { sequence: "Ctrl+B"; onActivated: win.toggleLeft() }
    Shortcut { sequence: "Ctrl+Alt+B"; onActivated: win.toggleRight() }
    Shortcut { sequence: "Ctrl+N"; onActivated: Commands.trigger("app.newSession") }
    Shortcut { sequence: "Ctrl+,"; onActivated: Commands.trigger("app.settings") }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            SplitView {
                id: split
                Layout.fillWidth: true
                Layout.fillHeight: true
                orientation: Qt.Horizontal

                handle: Rectangle {
                    implicitWidth: 1
                    color: SplitHandle.pressed ? Theme.focusRing : SplitHandle.hovered ? Theme.borderStrong : "transparent"
                    // Wider invisible grab area.
                    containmentMask: Item { x: -3; width: 7; height: split.height }
                    // The line under the top bars runs on through the handle (no 1px gap).
                    Rectangle { y: Theme.sizeTitleBar; width: parent.width; height: 1; color: Theme.border }
                }

                Item {
                    id: leftSlot
                    visible: !win.compact && win.leftVisible
                    SplitView.minimumWidth: Theme.sizeSidebarMin
                    SplitView.preferredWidth: Theme.sizeSidebarDefault
                    SplitView.maximumWidth: 420
                }
                CenterPane {
                    SplitView.fillWidth: true
                    SplitView.minimumWidth: Theme.sizeCenterMin
                    leftCollapsed: win.compact || !win.leftVisible
                    onToggleLeft: win.toggleLeft()
                    panelTab: win.rightTab
                    panelBottomTab: win.rightBottomTab
                    panelOpen: win.medium ? rightDrawer.visible : win.rightVisible
                    onPanelClicked: (tab) => win.showRightTab(tab)
                    onPanelPlaced: (pane, tab) => win.placeRightTab(pane, tab)
                    onSplitRequested: win.splitRight()
                }
                Item {
                    id: rightSlot
                    visible: !win.medium && win.rightVisible
                    SplitView.minimumWidth: Theme.sizeRightPanelMin
                    SplitView.preferredWidth: Theme.sizeRightPanelDefault
                }
            }
        }

        StatusBar {
            Layout.fillWidth: true
            onPaletteRequested: palette.open()
            onCustomizeRequested: settings.openPage("statusbar")
        }
    }

    // Panel contents are created once and reparented on breakpoint changes.
    LeftSidebar {
        id: leftContent
        parent: win.compact ? leftDrawer.contentItem : leftSlot
        anchors.fill: parent
        onSettingsRequested: settings.openPage("appearance")
        onCollapseRequested: win.toggleLeft()
        onAddProjectRequested: win.addProject()
    }
    RightPanel {
        id: rightContent
        parent: win.medium ? rightDrawer.contentItem : rightSlot
        anchors.fill: parent
        tab: win.rightTab
        bottomTab: win.rightBottomTab
        onTabPicked: (pane, tab) => win.placeRightTab(pane, tab)
        onPanelClicked: (tab) => win.showRightTab(tab)
        onSplitRequested: win.splitRight()
        onSplitClosed: win.rightBottomTab = ""
    }

    T.Drawer {
        id: leftDrawer
        edge: Qt.LeftEdge
        width: Math.min(300, win.width * 0.85)
        height: win.height
        interactive: win.compact
        contentItem: Item {}
        background: Rectangle { color: Theme.bgSidebar }
        T.Overlay.modal: Rectangle { color: Theme.bgOverlay }
    }
    T.Drawer {
        id: rightDrawer
        edge: Qt.RightEdge
        width: Math.min(420, win.width * 0.9)
        height: win.height
        interactive: false
        contentItem: Item {}
        background: Rectangle { color: Theme.bgSurface }
        T.Overlay.modal: Rectangle { color: Theme.bgOverlay }
    }
    onCompactChanged: if (!compact) leftDrawer.close()
    onMediumChanged: if (!medium) rightDrawer.close()

    Connections {
        target: Workspace
        function onDevOpen(what) { if (what === "settings:providers") settings.openPage("providers") }
        function onAddProjectRequested() { win.addProject() }
        function onToastRequested(text, kind) { toasts.show(text, kind) }
        function onPanelRequested(tab) {
            if (win.rightBottomTab !== tab) win.rightTab = tab
            if (win.medium) rightDrawer.open()
            else win.rightVisible = true
        }
    }
    function addProject() {
        folderDialog.active = true
        folderDialog.item.open()
    }
    Loader { id: folderDialog; active: false; sourceComponent: Component { ProjectFolderDialog {} } }
    // Skills of the open project (Settings → Skills, "/" in the composer, the agent).
    Binding { target: Skills; property: "projectRoot"; value: Workspace.currentProject ? Workspace.currentProject.path : "" }
    Timer { id: devTimer; interval: 200; onTriggered: Workspace.devOpen(/^(send|dialog|menu):/.test(win.startupOverlay) ? win.startupOverlay
                                   : win.startupOverlay.substring(win.startupOverlay.indexOf(":") + 1)) }
    Timer { id: sessionHookTimer; interval: 300; onTriggered: Workspace.devOpen(win.startupOverlay.split(":")[2]) }
    CommandPalette { id: palette }
    SettingsDialog { id: settings }

    SxDialog {
        id: about
        title: qsTr("About Skyrix Code")
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: qsTr("Native AI coding environment. Qt %1.").arg("6")
        }
        footerActions: [
            SxButton { text: qsTr("Close"); variant: "primary"; onClicked: about.close() }
        ]
    }

    SxToastHost {
        id: toasts
        anchors.fill: parent
        anchors.bottomMargin: Theme.sizeStatusBar
        z: 100
    }
}
