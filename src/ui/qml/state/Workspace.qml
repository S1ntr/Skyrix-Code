pragma Singleton
import QtQuick
import Skyrix

// UI facade over the C++ `Sessions` service (projects → sessions, transcript,
// run settings) plus UI-only lists. QML reads state here and calls Sessions
// through these functions; it never touches the database or network.
QtObject {
    id: ws

    // A project is a destination: a folder the agent works in. Sessions live under it.
    readonly property var projects: Sessions.projects

    // Dev/screenshot hook: asks a popover ("model", "destination") to open.
    signal devOpen(string what)
    // Asks the shell to show the folder picker.
    signal addProjectRequested()
    // Shows a side panel (opening a file shows the editor).
    signal panelRequested(string tab)
    // A short message in the corner (kind: info | success | warning | danger).
    signal toastRequested(string text, string kind)
    // Adds text to the composer that is on screen (an element picked in the browser).
    signal composerInsertRequested(string text)
    // Runs a command in the side panel's terminal (shown first), e.g. one the agent ran.
    // Kept until the terminal panel takes it: the panel may only be created by showing it.
    signal terminalRunRequested()
    property string pendingTerminalCommand: ""
    function runInTerminal(command) {
        pendingTerminalCommand = command
        panelRequested("terminal")
        terminalRunRequested()
    }
    function openFile(path, line) {
        if (Editor.openAt(path, line || 0) >= 0) panelRequested("editor")
    }

    readonly property string currentProjectId: Sessions.currentProjectId
    // Empty = drafting a new session in the current project.
    readonly property string currentSessionId: Sessions.currentSessionId

    readonly property var currentProject: projectById(currentProjectId)
    readonly property var currentSession: sessionById(currentSessionId)

    function projectById(id) {
        for (const p of projects) if (p.id === id) return p
        return null
    }
    function sessionById(id) {
        for (const p of projects) for (const s of p.sessions) if (s.id === id) return s
        return null
    }
    function projectOfSession(id) {
        for (const p of projects) for (const s of p.sessions) if (s.id === id) return p
        return null
    }
    function monogram(name) {
        const words = name.split(/[\s\-_]+/).filter(w => w.length > 0)
        if (words.length === 0) return "?"
        if (words.length === 1) return words[0].substring(0, 2).toUpperCase()
        return (words[0][0] + words[1][0]).toUpperCase()
    }
    function setExpanded(id, expanded) { Sessions.setExpanded(id, expanded) }
    function newSession(projectId) { Sessions.newSession(projectId) }
    function openSession(sessionId) { Sessions.openSession(sessionId) }

    // --- Run settings chosen in the composer -------------------------------
    readonly property string model: Sessions.model
    // The chosen level, or the nearest lower one the model takes (what a turn runs with).
    readonly property string effort: {
        const all = allEfforts.map(e => e.id)
        for (let i = all.indexOf(Sessions.effort); i >= 0; --i)
            if (efforts.some(e => e.id === all[i])) return all[i]
        return Sessions.effort
    }
    readonly property string permission: Sessions.permission

    // Models come only from connected providers' APIs (Settings → Models).
    readonly property var models: Providers.models
    // The current model as the picker shows it ({label, mono}), null when not offered.
    readonly property var modelInfo: models.find(m => m.id === model) || null
    readonly property var providers: {
        const seen = {}
        const out = []
        for (const m of models) if (!seen[m.provider]) { seen[m.provider] = true; out.push({ id: m.provider, label: m.providerName }) }
        return out
    }

    // Levels the current model takes (all of them when its source does not say).
    readonly property var efforts: modelInfo && modelInfo.efforts.length > 0
        ? allEfforts.filter(e => modelInfo.efforts.indexOf(e.id) >= 0) : allEfforts
    readonly property var allEfforts: [
        { id: "low",    label: qsTr("Low"),        hint: qsTr("Quick answers, small edits") },
        { id: "medium", label: qsTr("Medium"),     hint: qsTr("Everyday changes") },
        { id: "high",   label: qsTr("High"),       hint: qsTr("Multi-file work, recommended") },
        { id: "xhigh",  label: qsTr("Extra high"), hint: qsTr("Hard bugs, refactors") },
        { id: "max",    label: qsTr("Max"),        hint: qsTr("Slowest, most thorough") }
    ]
    readonly property var permissions: [
        { id: "ask",  label: qsTr("Ask before edits"), hint: qsTr("Approve every file change and command") },
        { id: "auto", label: qsTr("Auto-edit"),        hint: qsTr("Edit files freely, ask before commands") },
        { id: "plan", label: qsTr("Plan only"),        hint: qsTr("Read and propose, change nothing") },
        { id: "full", label: qsTr("Full auto"),        hint: qsTr("No prompts. Use in a worktree") }
    ]

    // Messages sent from the composer (newest last), for Up in an empty composer.
    property var sentPrompts: []
    function rememberPrompt(text) {
        const t = text.trim()
        if (t.length === 0) return
        const list = sentPrompts.filter(p => p !== t)
        list.push(t)
        sentPrompts = list.slice(-100)
    }

    function labelOf(list, id) {
        for (const o of list) if (o.id === id) return o.label
        return id
    }
}
