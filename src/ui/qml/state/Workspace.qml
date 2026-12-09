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
    // Settings → Appearance: the introduction again.
    signal onboardingRequested()
    // Shows a side panel (opening a file shows the editor).
    signal panelRequested(string tab)
    // A short message in the corner (kind: info | success | warning | danger).
    signal toastRequested(string text, string kind)
    // Adds text to the composer that is on screen (an element picked in the browser).
    signal composerInsertRequested(string text)
    // Shows a picture (an attachment) over the whole window.
    signal imageRequested(url source, string name)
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
    // Per project (by folder name): the user's own name and folder colour ("" = defaults).
    readonly property var projectColors: ["#3B82F6", "#6366F1", "#8B5CF6", "#EC4899", "#EF4444",
                                          "#F97316", "#F59E0B", "#22C55E", "#14B8A6"]
    property var projectLooks: {
        try { return JSON.parse(LayoutState.globalValue("projectLooks", "{}")) } catch (e) { return {} }
    }
    function projectColor(name) { const l = projectLooks[name]; return l && l.color ? l.color : "" }
    function projectLabel(name) { const l = projectLooks[name]; return l && l.label ? l.label : name }
    function setProjectLook(name, label, color) {
        const looks = Object.assign({}, projectLooks)
        const l = { label: label.trim() === name ? "" : label.trim(), color: color }
        if (!l.label && !l.color) delete looks[name]
        else looks[name] = l
        projectLooks = looks
        LayoutState.setGlobalValue("projectLooks", JSON.stringify(looks))
    }

    function setExpanded(id, expanded) { Sessions.setExpanded(id, expanded) }
    function newSession(projectId) { Sessions.newSession(projectId) }
    function openSession(sessionId) { Sessions.openSession(sessionId) }

    // --- Run settings chosen in the composer -------------------------------
    readonly property string model: Sessions.model
    // The chosen level, or the nearest lower one the model takes (what a turn runs with);
    // "off" where the model can switch thinking off, "on" for an on/off model.
    readonly property string effort: {
        const offered = (id) => efforts.some(e => e.id === id)
        if (Sessions.effort === "off" && offered("off")) return "off"
        if (thinking.kind === "toggle") return "on"
        const all = allEfforts.map(e => e.id)
        for (let i = all.indexOf(Sessions.effort); i >= 0; --i)
            if (offered(all[i])) return all[i]
        return offered("high") ? "high" : efforts.length > 0 ? efforts[0].id : Sessions.effort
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

    // How the current model thinks (from its source): {kind: levels | toggle | fixed | none,
    // off: can be switched off}. A model the sources say nothing about offers all levels.
    readonly property var thinking: modelInfo && modelInfo.thinking ? modelInfo.thinking
        : ({ kind: modelInfo && modelInfo.noEffort === true ? "none" : "levels", off: false })
    // The choices of the Thinking chip: the model's levels, or On; then Off where possible.
    readonly property var efforts: {
        let list = []
        if (thinking.kind === "levels")
            list = modelInfo && modelInfo.efforts.length > 0
                ? allEfforts.filter(e => modelInfo.efforts.indexOf(e.id) >= 0) : allEfforts
        else if (thinking.kind === "toggle")
            list = [{ id: "on", label: qsTr("On"), hint: qsTr("Thinks before it answers"), icon: "gauge-high" }]
        if (thinking.off)
            list = list.concat([{ id: "off", label: qsTr("Off"), hint: qsTr("Answers without thinking"), icon: "gauge-off" }])
        return list
    }
    readonly property var allEfforts: [
        { id: "low",    label: qsTr("Low"),        hint: qsTr("Quick answers, small edits"),   icon: "gauge-low" },
        { id: "medium", label: qsTr("Medium"),     hint: qsTr("Everyday changes"),             icon: "gauge-medium" },
        { id: "high",   label: qsTr("High"),       hint: qsTr("Multi-file work, recommended"), icon: "gauge-high" },
        { id: "xhigh",  label: qsTr("Extra high"), hint: qsTr("Hard bugs, refactors"),         icon: "gauge-xhigh" },
        { id: "max",    label: qsTr("Max"),        hint: qsTr("Slowest, most thorough"),       icon: "gauge-max" }
    ]
    readonly property var permissions: [
        { id: "ask",  label: qsTr("Ask before edits"), hint: qsTr("Approve every file change and command"), icon: "shield" },
        { id: "auto", label: qsTr("Auto-edit"),        hint: qsTr("Edit files freely, ask before commands"), icon: "pencil" },
        { id: "plan", label: qsTr("Plan only"),        hint: qsTr("Read and propose, change nothing"),       icon: "plan" },
        { id: "full", label: qsTr("Full auto"),        hint: qsTr("No prompts. Use in a worktree"),          icon: "zap" }
    ]

    // --- What is being written, per session ----------------------------------
    // Each session (and each project's new-session draft, "draft:<project>") keeps the text
    // and pictures its composer had, so switching sessions never carries them along.
    property var composerDrafts: ({})
    function composerDraft(key) { return composerDrafts[key] || null }
    function keepComposerDraft(key, d) {
        if (!key) return
        const all = Object.assign({}, composerDrafts)
        if (!d || (d.text.length === 0 && d.attachments.length === 0)) delete all[key]
        else all[key] = d
        composerDrafts = all
    }

    // Voice input belongs to the session it was started in. When that session's composer
    // leaves the screen (another session, the view replaced) the recording ends and its
    // text goes into that session's draft, never into the composer now on screen; coming
    // back while it is still being transcribed, the composer takes it over again.
    property string voiceKey: ""   // the session dictating ("" = none)
    property bool voiceHeld: false // its composer is away: the text goes to its draft
    property int voiceAt: 0        // where the spoken text sits in that draft
    property int voiceLen: 0
    function holdVoice(key, at, len) {
        if (voiceKey !== key || Voice.state === "idle") return
        voiceAt = at
        voiceLen = len
        voiceHeld = true
    }
    function releaseVoice() {
        voiceKey = ""
        voiceHeld = false
        voiceLen = 0
    }
    // Puts `text` in place of the held voice range of the draft (the grey preview).
    function spliceHeldVoice(text) {
        const d = composerDraft(voiceKey) || { text: "", cursor: 0, attachments: [] }
        const at = Math.min(voiceAt, d.text.length)
        let out = d.text.slice(0, at)
        let add = text.trim()
        if (add.length > 0 && at > 0 && !/\s/.test(out[at - 1])) add = " " + add
        const rest = d.text.slice(Math.min(at + voiceLen, d.text.length))
        if (add.length > 0 && rest.length > 0 && !/\s/.test(rest[0])) add += " "
        out += add + rest
        keepComposerDraft(voiceKey, { text: out, cursor: at + add.length, attachments: d.attachments })
        voiceLen = 0
    }
    readonly property Connections voiceRouting: Connections {
        target: Voice
        function onTranscribed(text, language) {
            if (ws.voiceHeld && ws.voiceKey.length > 0) ws.spliceHeldVoice(text)
        }
        function onFailed(message) { if (ws.voiceHeld) ws.toastRequested(message, "danger") }
        function onStateChanged() {
            if (Voice.state !== "idle" || !ws.voiceHeld) return
            if (ws.voiceLen > 0) ws.spliceHeldVoice("") // cancelled: the grey preview goes
            ws.releaseVoice()
        }
    }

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
