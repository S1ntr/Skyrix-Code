import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

ApplicationWindow {
    id: win
    width: 1440
    height: 900
    minimumWidth: 640
    minimumHeight: 480
    // Dev runs show the window themselves, without taking the user's focus.
    property bool startupHidden: false
    visible: !startupHidden
    title: "Skyrix Code"
    // Windows: the app draws its own title bar (WindowChrome); set once, never toggled.
    flags: WindowChrome.customFrame ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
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
    // Open panels side by side: as many columns as fit next to the chat.
    readonly property int rightSpace: width - (compact || !leftVisible ? 0 : leftSlot.width + 1) - Theme.sizeCenterMin - 1
    Binding {
        target: Panels
        property: "maxColumns"
        value: win.medium ? 1 : Math.max(1, Math.floor((win.rightSpace + 1) / (Theme.sizeRightPanelMin + 1)))
    }

    function toggleLeft() {
        if (compact) leftDrawer.visible ? leftDrawer.close() : leftDrawer.open()
        else leftVisible = !leftVisible
    }
    readonly property bool rightOpen: medium ? rightDrawer.visible : rightVisible
    function setRight(open) {
        if (medium) open ? rightDrawer.open() : rightDrawer.close()
        else rightVisible = open
    }
    property string lastPanel: "files" // reopened when the side panel is shown empty
    function toggleRight() {
        if (!rightOpen && Panels.panels.length === 0) Panels.open(lastPanel)
        setRight(!rightOpen)
    }
    // Opens a panel (below or beside the others) or, when it is open, leaves it there.
    function showPanel(panel) {
        // The editor is the left part of Files.
        Panels.open(panel === "editor" ? "files" : panel)
        setRight(true)
    }
    // /sidechat: the side chat panel comes up.
    Connections {
        target: Sessions
        function onSideRequested() { win.showPanel("sidechat") }
    }
    // A panel's icon in the top bar: shows the panel, or folds it away when it is shown.
    // Its content lives on while minimized (the agent keeps driving the browser).
    function togglePanel(panel) {
        if (rightOpen && Panels.isOpen(panel)) rightContent.minimizeRequested(panel)
        else showPanel(panel)
    }
    // An open file widens the side panel for the editor (left of the tree) and gives the
    // width back when the last one closes.
    property bool editorShown: false
    property real editorExtra: 0
    function fitEditor() {
        const on = Editor.documents.length > 0 && Panels.isOpen("files")
        if (on === editorShown) return
        editorShown = on
        if (medium || !rightVisible) { editorExtra = 0; return }
        const w = rightSlot.width
        if (on) {
            // As much as the chat can give while its composer keeps full chips; at least room
            // for the editor and a narrow tree when the window has it.
            const comfort = rightSpace + Theme.sizeCenterMin - Theme.sizeCenterComfort
            const files = Panels.arrange(w - 1, rightSlot.height).panels.files
            const needed = w + Math.max(0, Theme.sizeEditorMin + 1 + Theme.sizeFilesTreeMin - (files ? files.width : w))
            const target = Math.max(w, Math.min(w + Theme.sizeEditorDefault, Math.max(comfort, Math.min(needed, rightSpace))))
            editorExtra = target - w
            if (editorExtra <= 0) return
            Panels.widen("files", editorExtra, w - 1) // all of it to the column with Files
            rightSlot.SplitView.preferredWidth = target
        } else if (editorExtra > 0) {
            const target = Math.max(Theme.sizeRightPanelMin, w - editorExtra)
            Panels.widen("files", target - w, w - 1)
            rightSlot.SplitView.preferredWidth = target
            editorExtra = 0
        }
    }
    Connections {
        target: Editor
        function onDocumentsChanged() { Qt.callLater(win.fitEditor) }
    }
    // The side panel widens for a new column (leaving the chat comfortable room) and
    // gives the width back with it.
    property int rightColumns: -1
    function fitColumns() {
        const n = Panels.columns
        if (n === rightColumns || n === 0) return
        const before = rightColumns
        rightColumns = n
        if (before < 1 || medium || !rightVisible) return
        const w = rightSlot.width
        const column = w / before
        rightSlot.SplitView.preferredWidth = Math.max(Theme.sizeRightPanelMin * n,
            Math.min(rightSpace - 100, n > before ? w + (n - before) * Math.min(column, Theme.sizeRightPanelDefault) : column * n))
    }
    Connections {
        target: Panels
        function onChanged() {
            if (Panels.panels.length === 0) win.setRight(false) // the last one closed
            else win.lastPanel = Panels.panels[Panels.panels.length - 1]
            Qt.callLater(win.fitColumns)
            Qt.callLater(win.fitEditor)
        }
    }
    function setTheme(mode) {
        Theme.mode = mode
        LayoutState.setGlobalValue("theme", mode)
    }

    // Each session keeps its own side panel: which panels are open (and minimized), where,
    // and whether the side panel is shown. A session that never opened one shows nothing;
    // a draft keeps its own (per project) and passes it on to the session it becomes.
    property string layoutKey: ""
    function sessionLayoutKey() {
        return Sessions.currentSessionId.length > 0 ? Sessions.currentSessionId : "draft:" + Sessions.currentProjectId
    }
    function rememberSessionLayout() {
        if (layoutKey.length > 0) LayoutState.setSessionLayout(layoutKey, Panels.save(), rightVisible && Panels.panels.length > 0)
    }
    function showSessionLayout(key) {
        const l = LayoutState.sessionLayout(key)
        Panels.restore(l.panels || "")
        rightVisible = l.open === true && Panels.panels.length > 0
        if (medium && Panels.panels.length === 0) rightDrawer.close()
    }
    Connections {
        target: Sessions
        function onDraftStarted(projectId, sessionId) {
            win.rememberSessionLayout()
            LayoutState.moveSessionLayout(win.layoutKey, sessionId)
            win.layoutKey = sessionId
        }
        function onCurrentChanged() {
            const key = win.sessionLayoutKey()
            if (key === win.layoutKey) return
            win.rememberSessionLayout()
            win.layoutKey = key
            win.showSessionLayout(key)
        }
    }

    function saveLayout() {
        rememberSessionLayout()
        LayoutState.setValue("leftVisible", leftVisible)
        LayoutState.setValue("rightVisible", rightVisible)
        LayoutState.setValue("panels", Panels.save())
        LayoutState.setValue("split", split.saveState())
        LayoutState.sync()
    }

    Component.onCompleted: {
        const saved = startupTheme.length > 0 ? startupTheme : LayoutState.globalValue("theme", "dark")
        Theme.mode = Theme.themes.some(t => t.id === saved) ? saved : "dark"
        Prefs.applyAppearance()
        leftVisible = LayoutState.boolValue("leftVisible", true)
        rightVisible = LayoutState.boolValue("rightVisible", true)
        const ps = LayoutState.value("panels")
        if (ps) Panels.restore(ps)
        else Panels.open("files")
        // Layouts saved before the editor became part of Files.
        if (Panels.isOpen("editor")) { Panels.close("editor"); Panels.open("files") }
        // The session on screen: its own side panel once it has one (else the last layout).
        layoutKey = sessionLayoutKey()
        if (LayoutState.sessionLayout(layoutKey).panels !== undefined) showSessionLayout(layoutKey)
        if (Panels.panels.length === 0) rightVisible = false
        rightColumns = Panels.columns
        const s = LayoutState.value("split")
        if (s) split.restoreState(s)
        WindowChrome.install(win)
        applyChrome()
        if (startupOverlay === "onboarding" || (startupOverlay.indexOf("onboarding:") === 0)) {
            onboarding.start()
            onboarding.step = Number(startupOverlay.split(":")[1] || 0)
        } else if (startupOverlay === "" && !skyrixDevRun && LayoutState.globalValue("onboarding.done", "") !== "true")
            onboarding.start()
        if (startupOverlay === "palette") palette.open()
        else if (startupOverlay === "about") about.open()
        else if (startupOverlay === "settings") settings.openPage("appearance")
        else if (startupOverlay === "statusbar") settings.openPage("statusbar")
        else if (startupOverlay.indexOf("settings:") === 0) settings.openPage(startupOverlay.substring(9)) // settings:<page>
        else if (startupOverlay === "statusbar:drag") { settings.openPage("statusbar"); devTimer.start() }
        else if (startupOverlay.indexOf("panel:") === 0) {
            const p = startupOverlay.split(":")
            // panel:<name>[,<name>…], panel:split (files + editor), panel:hidden;
            // ~name: opened, then minimized; name!: an agent is working in it.
            const open = p[1] === "split" || p[1] === "hidden" ? ["files"] : p[1].split(",")
            Panels.restore("")
            for (let name of open) {
                const kept = name.startsWith("~"), busy = name.endsWith("!")
                name = name.replace(/^~|!$/g, "")
                if (name === "editor") name = "files"
                Panels.open(name)
                if (kept) Panels.minimize(name)
                if (busy) Panels.setBusy(name, true)
            }
            rightVisible = p[1] !== "hidden"
            devTimer.start()
        }
        else if (startupOverlay.indexOf("image:") === 0) // dev: the picture viewer
            imageViewer.show(Attachments.fileUrl(startupOverlay.substring(6)), startupOverlay.substring(startupOverlay.lastIndexOf("/") + 1))
        else if (startupOverlay === "toast:update") updateNotice("0.2.0") // dev: the new-version notice
        else if (startupOverlay === "toast:limit") { // dev: both plan-limit toasts
            limitToast("claude", "fiveHour", 80, new Date(Date.now() + 2 * 3600000).toISOString())
            limitToast("claude", "weekly", 95, new Date(Date.now() + 3 * 86400000).toISOString())
        }
        else if (startupOverlay === "notifications" || startupOverlay === "notifications:empty") { // dev: the bell's history
            if (startupOverlay === "notifications") {
                toasts.show(qsTr("Nothing to compact in this session"), "info")
                limitToast("claude", "fiveHour", 82, new Date(Date.now() + 2 * 3600000).toISOString())
                toasts.show(qsTr("API budget used up: $%1 of $%2 this month").arg("50.00").arg("50.00"), "danger")
                updateNotice("0.2.0")
            }
            notifications.open()
        }
        else if (startupOverlay === "providers") settings.openPage("providers")
        else if (startupOverlay.indexOf("providers:") === 0) { settings.openPage("providers"); devTimer.start() }
        else if (startupOverlay === "statistics") settings.openPage("statistics")
        else if (startupOverlay === "mcp") settings.openPage("mcp")
        else if (startupOverlay === "permissions") settings.openPage("permissions")
        else if (startupOverlay.indexOf("mcp:") === 0) { settings.openPage("mcp"); devTimer.start() }
        else if (startupOverlay.indexOf("connections:") === 0) { settings.openPage("connections"); devTimer.start() }
        else if (startupOverlay === "accounts") settings.openPage("subscriptions")
        else if (startupOverlay === "search") settings.openPage("search")
        else if (startupOverlay === "skills") settings.openPage("skills")
        else if (startupOverlay.indexOf("skills:") === 0) { settings.openPage("skills"); devTimer.start() }
        else if (startupOverlay.indexOf("popover:") === 0) devTimer.start()
        else if (startupOverlay.indexOf("send:") === 0 || startupOverlay.indexOf("dialog:") === 0
                 || startupOverlay.indexOf("menu:") === 0 || startupOverlay.indexOf("attach:") === 0) devTimer.start()
        else if (startupOverlay.indexOf("session:") === 0) {
            // session:<id> or session:<id>:<hook> (e.g. session:s-tokens:changes)
            const parts = startupOverlay.substring(8).split(":")
            Workspace.openSession(parts[0])
            if (parts.length > 1 && parts[1].indexOf("panel=") === 0) { // session:<id>:panel=<name>
                Panels.restore("")
                Panels.open(parts[1].substring(6))
                rightVisible = true
            } else if (parts.length > 1) sessionHookTimer.start()
        }
    }
    onClosing: saveLayout()

    // Native title bar follows the theme (Windows: DWM caption colours).
    function applyChrome() {
        WindowChrome.apply(win, Theme.bgSidebar, Theme.textSecondary, Theme.border, Theme.isDark)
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
            case "view.browser":
            case "view.terminal":
            case "view.files":
            case "view.editor":
            case "view.session": win.showPanel(id.substring(5)); break
            case "theme.dark": win.setTheme(Theme.themeId(Theme.motif === "highContrast" ? "classic" : Theme.motif, true)); break
            case "theme.light": win.setTheme(Theme.themeId(Theme.motif === "highContrast" ? "classic" : Theme.motif, false)); break
            case "theme.highContrast": win.setTheme("highContrast"); break
            case "theme.classic":
            case "theme.midnight":
            case "theme.ember":
            case "theme.forest":
            case "theme.aurora":
            case "theme.sakura":
            case "theme.brass":
            case "theme.volt": win.setTheme(Theme.themeId(id.substring(6), Theme.isDark)); break
            case "session.compact": if (!Sessions.compact()) toasts.show(qsTr("Nothing to compact in this session"), "info"); break
            case "app.newSession": if (Workspace.currentProject) Workspace.newSession(Workspace.currentProjectId); break
            case "app.settings": settings.openPage("appearance"); break
            case "app.palette": palette.open(); break
            case "app.statusBar": settings.openPage("statusbar"); break
            case "help.about": about.open(); break
            }
        }
    }

    // Key sequences are the user's (Settings → Keyboard shortcuts), defaults in main.cpp: every
    // command with one gets a Shortcut. Voice input has its own in the composer (only while typing).
    Repeater {
        model: { Commands.shortcuts; return Commands.commandList().filter(c => c.shortcut && c.id !== "voice.toggle") }
        delegate: Item {
            required property var modelData
            Shortcut { sequence: modelData.shortcut; onActivated: Commands.trigger(modelData.id) }
        }
    }
    Shortcut {
        sequence: "Ctrl+Shift+P"
        enabled: !Object.values(Commands.shortcuts).includes("Ctrl+Shift+P")
        onActivated: palette.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        // Under the introduction the app is only a blurred backdrop.
        layer.enabled: onboarding.visible
        layer.effect: MultiEffect {
            autoPaddingEnabled: false
            blurEnabled: true
            blur: 1.0
            blurMax: 64
            saturation: -0.3
        }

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
                    panelOpen: win.rightOpen
                    onPanelClicked: (panel) => win.togglePanel(panel)
                    onTogglePanel: win.toggleRight()
                }
                Item {
                    id: rightSlot
                    visible: !win.medium && win.rightVisible
                    SplitView.minimumWidth: Theme.sizeRightPanelMin * Math.max(1, Panels.columns) + (win.editorShown ? Theme.sizeEditorMin : 0)
                    SplitView.preferredWidth: Theme.sizeRightPanelDefault
                }
            }
        }

        StatusBar {
            Layout.fillWidth: true
            onPaletteRequested: palette.open()
            onCustomizeRequested: settings.openPage("statusbar")
            onNotificationsRequested: notifications.toggle()
            unread: toasts.unread
            notificationsOpen: notifications.visible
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
        onPanelClicked: (panel) => win.togglePanel(panel)
        onHideRequested: win.setRight(false)
    }

    // Window buttons (own title bar): above everything, dialogs and the introduction too.
    T.Popup {
        id: captionButtons
        enabled: WindowChrome.customFrame
        visible: WindowChrome.customFrame && win.visible
        implicitWidth: contentItem.implicitWidth
        implicitHeight: contentItem.implicitHeight
        x: win.width - width
        y: 0
        z: 10000
        padding: 0
        modal: false
        focus: false
        closePolicy: T.Popup.NoAutoClose
        background: null
        contentItem: SxCaptionButtons { window: win }
    }

    T.Drawer {
        id: leftDrawer
        edge: Qt.LeftEdge
        width: Math.min(300, win.width * 0.85)
        height: win.height
        interactive: win.compact
        enter: Transition { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        exit: Transition { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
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
        enter: Transition { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        exit: Transition { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
        contentItem: Item {}
        background: Rectangle { color: Theme.bgSurface }
        T.Overlay.modal: Rectangle { color: Theme.bgOverlay }
    }
    onCompactChanged: if (!compact) leftDrawer.close()
    onMediumChanged: if (!medium) rightDrawer.close()

    Connections {
        target: Workspace
        function onDevOpen(what) { if (what.indexOf("settings:") === 0) settings.openPage(what.substring(9)) }
        function onAddProjectRequested() { win.addProject() }
        function onToastRequested(text, kind) { toasts.show(text, kind) }
        function onPanelRequested(panel) {
            win.showPanel(panel)
        }
    }
    // Plan limits: a toast when the active account passes 80 % and 95 % of a window.
    Connections {
        target: Accounts
        function onLimitWarning(service, window, percent, resets) { win.limitToast(service, window, percent, resets) }
        // Settings → Advanced → Switch accounts by usage.
        function onAutoSwitched(service, name, from, to, window, percent) {
            toasts.show(qsTr("%1: switched to %2. %3 had used %4% of its %5.").arg(name).arg(to).arg(from).arg(percent)
                            .arg(window === "weekly" ? qsTr("weekly limit") : qsTr("5-hour limit")), "info", 8000)
        }
        function onAutoSwitchExhausted(service, name, threshold, resets) {
            const when = resets.length === 0 ? ""
                : " " + qsTr("The first one is free again %1.").arg(Qt.formatDateTime(new Date(resets), "ddd HH:mm"))
            toasts.notify(qsTr("All %1 accounts are used up").arg(name),
                          qsTr("Every signed-in account is over %1% of its limit, so nothing was switched.").arg(threshold) + when,
                          qsTr("Subscriptions"), "accounts:" + service)
        }
    }
    // The editor's language features: no definition, one outside the project…
    Connections {
        target: Editor
        function onNotice(message) { toasts.show(message, "", 5000) }
    }
    // Monthly API budget (Settings → Usage): a toast at 80 % and when it is used up.
    Connections {
        target: Stats
        function onBudgetWarning(percent, spent, budget) {
            toasts.show(percent >= 100 ? qsTr("API budget used up: $%1 of $%2 this month").arg(spent.toFixed(2)).arg(budget.toFixed(2))
                                       : qsTr("%1% of the monthly API budget used: $%2 of $%3").arg(percent).arg(spent.toFixed(2)).arg(budget.toFixed(2)),
                        percent >= 100 ? "danger" : "warning", 8000)
        }
    }
    function limitToast(service, window, percent, resets) {
        const name = service.charAt(0).toUpperCase() + service.slice(1)
        const which = window === "weekly" ? qsTr("weekly limit") : qsTr("5-hour limit")
        const when = resets.length === 0 ? ""
            : " · " + qsTr("resets %1").arg(Qt.formatDateTime(new Date(resets), window === "weekly" ? "ddd HH:mm" : "HH:mm"))
        toasts.show(qsTr("%1: %2% of the %3 used").arg(name).arg(percent).arg(which) + when,
                    percent >= 95 ? "danger" : "warning", 8000)
    }
    function addProject() {
        folderDialog.active = true
        folderDialog.item.open()
    }
    Loader { id: folderDialog; active: false; sourceComponent: Component { ProjectFolderDialog {} } }
    // Skills of the open project (Settings → Skills, "/" in the composer, the agent).
    Binding { target: Skills; property: "projectRoot"; value: Workspace.currentProject ? Workspace.currentProject.path : "" }
    Timer { id: devTimer; interval: 200; onTriggered: Workspace.devOpen(/^(send|dialog|menu|attach):/.test(win.startupOverlay) ? win.startupOverlay
                                   : win.startupOverlay.substring(win.startupOverlay.indexOf(":") + 1)) }
    Timer { id: sessionHookTimer; interval: 300; onTriggered: Workspace.devOpen(win.startupOverlay.split(":")[2]) }
    CommandPalette { id: palette }
    SxImageViewer { id: imageViewer }
    Connections {
        target: Workspace
        function onImageRequested(source, name) { imageViewer.show(source, name) }
    }
    Connections {
        target: Attachments
        function onImageCopied(ok) { if (!ok) toasts.show(qsTr("Couldn't copy the image"), "danger") }
    }
    // Above the introduction, which opens settings pages from its steps.
    SettingsDialog { id: settings; z: 1 }
    // First run (and Settings → Appearance → Show the introduction).
    Onboarding {
        id: onboarding
        onSettingsRequested: (page) => settings.openPage(page)
    }
    Connections {
        target: Workspace
        function onOnboardingRequested() { settings.close(); onboarding.start() }
    }
    // A newer version found by the daily check: said once, installed only from Settings.
    Connections {
        target: Updates
        function onUpdateFound(version) {
            if (LayoutState.globalValue("updates.announced", "") === version) return
            LayoutState.setGlobalValue("updates.announced", version)
            toasts.show(qsTr("Skyrix Code %1 is available. Settings → Updates.").arg(version), "info")
        }
    }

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
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            muted: true
            font.pixelSize: Theme.fontSizeSm
            text: qsTr("An independent open-source project, not affiliated with, endorsed by or sponsored by Anthropic, OpenAI or Google. Claude, ChatGPT, Codex and Gemini are trademarks of their owners.")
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
        onActionTriggered: (id) => {
            if (id.indexOf("update:") === 0) settings.openPage("updates")
            else if (id.indexOf("accounts:") === 0) settings.openPage("subscriptions")
        }
        onActionDismissed: (id) => { if (id.indexOf("update:") === 0) Updates.dismissNotice(id.substring(7)) }
    }
    // The bell's history, above the status bar's right end.
    NotificationCenter {
        id: notifications
        host: toasts
        parent: T.Overlay.overlay
        x: win.width - width - Theme.spaceSm
        y: win.height - Theme.sizeStatusBar - height - Theme.spaceXs
    }
    // A newer version is out (checked in the background): a notice until it is answered.
    function updateNotice(version) {
        toasts.notify(qsTr("Skyrix Code %1 is out").arg(version),
                      qsTr("A new version with fixes and improvements. Updating takes a moment."),
                      qsTr("Update"), "update:" + version)
    }
    Connections {
        target: Updates
        // Not while the Updates page itself shows it.
        function onUpdateFound(version) { if (!(settings.visible && settings.page === "updates")) win.updateNotice(version) }
    }
}
