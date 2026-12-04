pragma Singleton
import QtQuick

// UI state for projects → sessions and the composer's run settings.
// Mock data until the C++ SessionManager (phase 2) takes over; the shape of this
// object is the contract the shell is built against.
QtObject {
    id: ws

    // A project is a destination: a folder the agent works in. Sessions live under it.
    property var projects: [
        { id: "skyrix", name: "Skyrix Code", path: "~/Desktop/Skyrix/Projects/Skyrix Code", branch: "main", expanded: true,
          sessions: [
              { id: "s-tokens",   title: "Design system tokens",      agent: "Skyrix",      time: "2m",  running: true },
              { id: "s-provider", title: "Provider registry",          agent: "Claude Code", time: "2h",  running: false },
              { id: "s-pty",      title: "Terminal spike with ConPTY", agent: "Codex",       time: "Wed", running: false }
          ] },
        { id: "web", name: "Skyrix Website", path: "~/Projects/skyrix-web", branch: "redesign", expanded: true,
          sessions: [
              { id: "s-hero",  title: "Landing page hero",   agent: "Skyrix", time: "1d", running: false },
              { id: "s-blog",  title: "Blog MDX pipeline",   agent: "Codex",  time: "3d", running: false }
          ] },
        { id: "billing", name: "Billing API", path: "~/work/billing-api", branch: "main", expanded: false,
          sessions: [
              { id: "s-stripe", title: "Stripe webhook retries", agent: "Claude Code", time: "1w", running: false }
          ] }
    ]

    // Dev/screenshot hook: asks a popover ("model", "destination") to open.
    signal devOpen(string what)

    property string currentProjectId: "skyrix"
    // Empty = drafting a new session in the current project.
    property string currentSessionId: ""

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
    function setExpanded(id, expanded) {
        projects = projects.map(p => p.id === id ? Object.assign({}, p, { expanded: expanded }) : p)
    }
    function newSession(projectId) {
        currentProjectId = projectId
        currentSessionId = ""
        setExpanded(projectId, true)
    }
    function openSession(sessionId) {
        const p = projectOfSession(sessionId)
        if (!p) return
        currentProjectId = p.id
        currentSessionId = sessionId
    }

    // --- Run settings chosen in the composer -------------------------------
    property string agent: "skyrix"
    property string model: "claude-opus-5-5"
    property string effort: "high"
    property string permission: "ask"

    readonly property var agents: [
        { id: "skyrix", label: "Skyrix agent", hint: qsTr("Built-in agent, any API provider") },
        { id: "claude", label: "Claude Code",  hint: qsTr("Your Claude subscription via the official CLI") },
        { id: "codex",  label: "Codex",        hint: qsTr("Your ChatGPT plan via codex app-server") },
        { id: "gemini", label: "Gemini CLI",   hint: qsTr("Agent Client Protocol") }
    ]
    // Placeholder catalogue; phase 2 fills it from each provider's listModels().
    readonly property var providers: [
        { id: "anthropic",  label: "Anthropic" },
        { id: "openai",     label: "OpenAI" },
        { id: "google",     label: "Google" },
        { id: "openrouter", label: "OpenRouter" },
        { id: "local",      label: qsTr("Local") }
    ]
    readonly property var models: [
        { id: "claude-opus-5-5",   provider: "anthropic", context: "1M",   hint: qsTr("Best for most work") },
        { id: "claude-sonnet-5-5", provider: "anthropic", context: "1M",   hint: qsTr("Faster and cheaper") },
        { id: "claude-haiku-5-5",  provider: "anthropic", context: "1M",   hint: qsTr("Subagents and quick edits") },
        { id: "claude-fable-5-2",  provider: "anthropic", context: "1M",   hint: qsTr("Most capable, slowest") },
        { id: "gpt-5",             provider: "openai",    context: "400k", hint: qsTr("General coding") },
        { id: "gpt-5-mini",        provider: "openai",    context: "400k", hint: qsTr("Cheap and fast") },
        { id: "gpt-5-codex",       provider: "openai",    context: "400k", hint: qsTr("Tuned for agents") },
        { id: "gemini-2.5-pro",    provider: "google",    context: "1M",   hint: qsTr("Long context") },
        { id: "gemini-2.5-flash",  provider: "google",    context: "1M",   hint: qsTr("Fast") },
        { id: "deepseek/deepseek-chat-v3", provider: "openrouter", context: "128k", hint: qsTr("Via OpenRouter") },
        { id: "x-ai/grok-4",       provider: "openrouter", context: "256k", hint: qsTr("Via OpenRouter") },
        { id: "qwen2.5-coder:32b", provider: "local",     context: "32k",  hint: qsTr("Ollama on this machine") },
        { id: "llama3.3:70b",      provider: "local",     context: "128k", hint: qsTr("Ollama on this machine") }
    ]

    readonly property var efforts: [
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

    function labelOf(list, id) {
        for (const o of list) if (o.id === id) return o.label
        return id
    }
}
