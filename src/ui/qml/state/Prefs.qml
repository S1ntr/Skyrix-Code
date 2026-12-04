pragma Singleton
import QtQuick
import Skyrix

// User preferences that shape the shell. Persisted through LayoutState (C++).
QtObject {
    id: prefs

    // Everything the status bar can show. Order and visibility are the user's.
    readonly property var statusCatalog: [
        { id: "branch",  label: qsTr("Git branch"),        hint: qsTr("Branch of the current project") },
        { id: "agent",   label: qsTr("Agent and model"),   hint: qsTr("What runs the current session") },
        { id: "context", label: qsTr("Context window"),    hint: qsTr("How full the session context is") },
        { id: "claude",  label: qsTr("Claude usage"),      hint: qsTr("5-hour and weekly subscription limits") },
        { id: "codex",   label: qsTr("Codex usage"),       hint: qsTr("ChatGPT plan rate limits") },
        { id: "spend",   label: qsTr("Tokens today"),      hint: qsTr("Tokens used by all requests today") },
        { id: "palette", label: qsTr("Command palette"),   hint: qsTr("Shortcut hint, opens the palette") }
    ]
    readonly property var statusDefault: [
        { id: "branch", visible: true }, { id: "context", visible: true },
        { id: "claude", visible: true }, { id: "codex", visible: true },
        { id: "spend", visible: true }, { id: "agent", visible: false },
        { id: "palette", visible: true }
    ]

    // [{ id, visible }] in display order.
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

    Component.onCompleted: {
        const raw = LayoutState.globalValue("statusBar", "")
        if (!raw) return
        try {
            const saved = JSON.parse(raw).filter(i => catalogEntry(i.id) !== null)
            // Items added to the catalog later appear hidden at the end.
            for (const c of statusCatalog)
                if (!saved.some(i => i.id === c.id)) saved.push({ id: c.id, visible: false })
            statusItems = saved
        } catch (e) {
            statusItems = statusDefault
        }
    }
}
