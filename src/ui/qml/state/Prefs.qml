pragma Singleton
import QtQuick
import Skyrix

// User preferences that shape the shell. Persisted through LayoutState (C++).
QtObject {
    id: prefs

    // Everything the status bar can show. Order and visibility are the user's.
    readonly property var statusCatalog: [
        { id: "branch",  label: qsTr("Git branch"),        hint: qsTr("Branch of the current project") },
        { id: "agent",   label: qsTr("Model"),             hint: qsTr("Model of the current session") },
        { id: "context", label: qsTr("Context window"),    hint: qsTr("How full the session context is") },
        { id: "plan",    label: qsTr("Plan usage (current model)"), hint: qsTr("Limits of the active account of the plan the current model runs on"), windows: true },
        { id: "claude",  label: qsTr("Claude usage"),      hint: qsTr("Limits of the active Claude account"), windows: true },
        { id: "codex",   label: qsTr("ChatGPT usage"),     hint: qsTr("Limits of the active ChatGPT account"), windows: true },
        { id: "gemini",  label: qsTr("Gemini usage"),      hint: qsTr("Limits of the active Gemini account"), windows: true },
        { id: "opencode", label: qsTr("OpenCode usage"),   hint: qsTr("Limits of the active OpenCode account"), windows: true },
        { id: "antigravity", label: qsTr("Antigravity usage"), hint: qsTr("Limits of the active Antigravity account"), windows: true },
        { id: "spend",   label: qsTr("Tokens today"),      hint: qsTr("Tokens used by all requests today") },
        { id: "palette", label: qsTr("Command palette"),   hint: qsTr("Shortcut hint, opens the palette") }
    ]
    readonly property var statusDefault: [
        { id: "branch", visible: true }, { id: "context", visible: true },
        { id: "plan", visible: true, fiveHour: true, weekly: true },
        { id: "claude", visible: false, fiveHour: true, weekly: true },
        { id: "codex", visible: false, fiveHour: true, weekly: true },
        { id: "gemini", visible: false, fiveHour: true, weekly: true },
        { id: "opencode", visible: false, fiveHour: true, weekly: true },
        { id: "antigravity", visible: false, fiveHour: true, weekly: true },
        { id: "spend", visible: true }, { id: "agent", visible: false },
        { id: "palette", visible: true }
    ]

    // [{ id, visible, fiveHour?, weekly? }] in display order. Usage items show the
    // 5-hour and/or weekly window (missing = shown).
    property var statusItems: statusDefault

    function catalogEntry(id) {
        for (const c of statusCatalog) if (c.id === id) return c
        return null
    }

    function setStatusItems(items) {
        statusItems = items
        LayoutState.setGlobalValue("statusBar", JSON.stringify(items))
    }

    function resetStatusItems() { setStatusItems(statusDefault) }

    // Appearance (Settings → Appearance): applied to Theme at start and on change.
    readonly property var fontScales: [0.92, 1.0, 1.08, 1.16]
    readonly property var densities: [0.85, 1.0, 1.15]
    property real fontScale: Number(LayoutState.globalValue("ui.fontScale", 1)) || 1
    property real density: Number(LayoutState.globalValue("ui.density", 1)) || 1
    property bool reduceMotion: LayoutState.globalValue("ui.reduceMotion", "false") === "true"
    function applyAppearance() {
        Theme.fontScale = fontScale
        Theme.density = density
        Theme.reduceMotion = reduceMotion
    }
    function setFontScale(v) { fontScale = v; LayoutState.setGlobalValue("ui.fontScale", String(v)); applyAppearance() }
    function setDensity(v) { density = v; LayoutState.setGlobalValue("ui.density", String(v)); applyAppearance() }
    function setReduceMotion(on) { reduceMotion = on; LayoutState.setGlobalValue("ui.reduceMotion", on ? "true" : "false"); applyAppearance() }

    // Sidebar: a collapsed project still lists its sessions where something is happening
    // (the agent works, or waits for the user). On unless the user turned it off.
    property bool sidebarActiveSessions: LayoutState.globalValue("sidebar.activeSessions", "true") !== "false"
    function setSidebarActiveSessions(on) {
        sidebarActiveSessions = on
        LayoutState.setGlobalValue("sidebar.activeSessions", on ? "true" : "false")
    }

    // Terminal text size in pixels (Settings → Appearance).
    readonly property int terminalFontDefault: Theme.fontSizeMd
    property int terminalFontSize: Number(LayoutState.globalValue("terminal.fontSize", terminalFontDefault)) || terminalFontDefault
    function setTerminalFontSize(px) {
        terminalFontSize = Math.max(9, Math.min(24, px))
        LayoutState.setGlobalValue("terminal.fontSize", terminalFontSize)
    }

    Component.onCompleted: {
        const raw = LayoutState.globalValue("statusBar", "")
        if (!raw) return
        try {
            // Before the item that follows the current model: it takes the place (and the
            // windows) of the first per-service one, which then hides (the user can show it).
            let list = JSON.parse(raw)
            const old = list.find(i => i.id === "claude") || list.find(i => i.id === "codex")
            if (old && !list.some(i => i.id === "plan")) {
                list.splice(list.indexOf(old), 0, { id: "plan", visible: old.visible, fiveHour: old.fiveHour, weekly: old.weekly })
                for (const i of list) if (i.id === "claude" || i.id === "codex") i.visible = false
            }
            const saved = list.filter(i => catalogEntry(i.id) !== null)
            // Items added to the catalog later appear hidden at the end.
            for (const c of statusCatalog)
                if (!saved.some(i => i.id === c.id)) saved.push({ id: c.id, visible: false })
            statusItems = saved
        } catch (e) {
            statusItems = statusDefault
        }
    }
}
