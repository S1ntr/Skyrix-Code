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

    // The side panel's session: the open one, or "draft:<project>" for a new one. Each keeps
    // its own files (the editor's tabs, the tree's open folders) and terminals; switching
    // sessions puts one's away and brings the other's back as it was. `panelRoot` is its
    // folder (its sandbox, else the project); both change together (the folder first), after
    // panelSessionLeaving(the one going away).
    property string panelSession: ""
    property string panelRoot: ""
    signal panelSessionLeaving(string session)
    signal panelSessionRenamed(string from, string to) // a draft became a session
    signal panelSessionClosed(string session)          // a session was deleted
    function syncPanelSession() {
        const key = currentSessionId.length > 0 ? currentSessionId : "draft:" + currentProjectId
        const folder = Sessions.currentRoot
        if (key === panelSession && folder === panelRoot) return
        if (key !== panelSession) panelSessionLeaving(panelSession)
        Editor.show(key, folder)
        panelRoot = folder // first: a panel shows the session's own state in its folder
        panelSession = key
    }
    Component.onCompleted: syncPanelSession()
    readonly property Connections panelRouting: Connections {
        target: Sessions
        function onCurrentChanged() { ws.syncPanelSession() }
        function onSandboxChanged() { ws.syncPanelSession() }
        // Before the session shows: the draft's panels are the new session's.
        function onDraftStarted(projectId, sessionId) {
            const from = "draft:" + projectId
            if (ws.panelSession !== from) return
            Editor.renameSession(from, sessionId)
            ws.panelSessionRenamed(from, sessionId) // first: the panels keep what they show
            ws.panelSession = sessionId
        }
    }
    readonly property Connections panelClosing: Connections {
        target: Sessions.browser
        function onSessionClosed(session) {
            Editor.forgetSession(session)
            ws.panelSessionClosed(session)
        }
    }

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
    // Per project (by folder name): the user's own name and colour ("" = defaults).
    readonly property var projectColors: ["#2563EB", "#4F46E5", "#7C3AED", "#A21CAF", "#DB2777",
                                          "#DC2626", "#C2410C", "#A16207", "#15803D", "#0F766E",
                                          "#0E7490", "#475569"]
    property var projectLooks: {
        try { return JSON.parse(LayoutState.globalValue("projectLooks", "{}")) } catch (e) { return {} }
    }
    // The colour the user picked, "" when they left it on automatic.
    function projectColor(name) { const l = projectLooks[name]; return l && l.color ? l.color : "" }
    // Automatic colour: picked from the palette by the folder name, so a project keeps it everywhere
    // and across restarts, and different projects mostly differ.
    function projectAutoColor(name) {
        let h = 2166136261
        for (let i = 0; i < name.length; ++i) h = Math.imul(h ^ name.charCodeAt(i), 16777619)
        return projectColors[(h >>> 0) % projectColors.length]
    }
    function projectTint(name) { const c = projectColor(name); return c.length > 0 ? c : projectAutoColor(name) }
    // Readable ink on a colour swatch: white on dark, dark on light.
    function inkOn(c) {
        const col = Qt.color(c)
        const lin = v => v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        const l = 0.2126 * lin(col.r) + 0.7152 * lin(col.g) + 0.0722 * lin(col.b)
        return l > 0.4 ? "#16181D" : "#FFFFFF"
    }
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
    function setPinned(id, pinned) { Sessions.setPinned(id, pinned) }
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
    // Adds text and ready attachments ({path, name, kind, …}) to the message of session `key`
    // (a session id or "draft:<project>") without losing what is written or attached there:
    // the composer on screen takes it (and the focus) when it is that session's, otherwise
    // it waits in the session's draft. True when the composer on screen took it.
    signal composerAddRequested(string key, string text, var attachments)
    property bool composerTook: false // set by the composer that took the last request
    property int draftAttachmentKey: 0
    function addToComposer(key, text, attachments) {
        if (!key) return false
        composerTook = false
        composerAddRequested(key, text, attachments)
        if (composerTook) return true
        const d = composerDraft(key) || { text: "", cursor: 0, attachments: [] }
        const t = d.text.trim().length > 0 ? d.text.replace(/\s+$/, "") + "\n" + text : text
        const list = d.attachments.slice()
        for (const a of attachments) {
            if (list.some(x => x.path === a.path)) continue
            // Keys below zero: never one a composer hands out (they count up from 1).
            list.push(Object.assign({ key: -(++draftAttachmentKey), ticket: -1, loading: false }, a))
        }
        keepComposerDraft(key, { text: t, cursor: t.length, attachments: list })
        return false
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
