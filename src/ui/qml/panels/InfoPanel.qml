import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Info: everything worth knowing about the open project and session in one
// place, top to bottom by how often it matters: the project (folder, branch), its changes
// in git (lines added and removed), the context window, the subagents (with controls),
// the memory files the agent reads, background commands and MCP servers. Only real data.
Item {
    id: root
    readonly property real tokens: Sessions.contextTokens
    readonly property var info: Sessions.projectInfo
    readonly property bool hasProject: (info.path || "").length > 0
    readonly property var files: info.files || []
    readonly property var memory: info.memory || []
    readonly property var hooksInfo: Sessions.hooks
    readonly property var hookList: hooksInfo.hooks || []
    // While a subagent is renamed the list holds still (its row keeps the text field).
    property string openAgent: ""
    property string renamingAgent: ""
    property var agents: Sessions.agents
    Connections {
        target: Sessions
        function onAgentsChanged() { if (root.renamingAgent.length === 0) root.agents = Sessions.agents }
    }
    onRenamingAgentChanged: if (renamingAgent.length === 0) agents = Sessions.agents
    readonly property var background: Sessions.backgroundCommands
    readonly property bool hasContext: Workspace.currentSessionId.length > 0
    readonly property var contextInfo: Sessions.contextInfo
    // The agent's own count when it gave one, as in the composer's meter and the details.
    readonly property var contextDetail: contextInfo.detail || ({})
    readonly property bool contextCounted: contextDetail.categories !== undefined
    readonly property real contextUsed: contextCounted ? contextDetail.total : root.tokens
    readonly property real contextWindow: contextCounted && contextDetail.window > 0 ? contextDetail.window : contextInfo.window || 0
    // The details stay open or closed across restarts.
    property bool contextOpen: LayoutState.globalValue("info.contextOpen", "false") === "true"
    onContextOpenChanged: LayoutState.setGlobalValue("info.contextOpen", contextOpen ? "true" : "false")
    function count(n) {
        return n >= 1e6 ? (n / 1e6).toFixed(n >= 1e7 ? 0 : 1).replace(/\.0$/, "") + "M"
             : n >= 1e3 ? (n / 1e3).toFixed(n >= 1e5 ? 0 : 1).replace(/\.0$/, "") + "k"
             : String(Math.round(n))
    }
    readonly property var mcpServers: Mcp.servers
    readonly property bool hasMcp: mcpServers.length > 0 || Mcp.configErrors.length > 0
    // "" = the overview; "changes" = the changed files, with a way back.
    property string page: ""
    onHasProjectChanged: if (!hasProject) page = ""

    function statusColor(s) {
        return s === "M" || s === "R" ? Theme.warning : s === "A" || s === "?" ? Theme.success : Theme.danger
    }
    function diffText(added, removed) {
        let out = []
        if (added > 0) out.push("<font color=\"" + Theme.success + "\">+" + added + "</font>")
        if (removed > 0) out.push("<font color=\"" + Theme.danger + "\">−" + removed + "</font>")
        return out.join(" ")
    }
    function fileName(p) { return p.substring(p.lastIndexOf("/") + 1) }
    function dirName(p) { const i = p.lastIndexOf("/"); return i > 0 ? p.substring(0, i) : "" }
    function size(bytes) { return bytes >= 1024 ? Math.round(bytes / 1024) + " KB" : bytes + " B" }

    // Fresh whenever it is shown, after each turn, and every few seconds while visible.
    onVisibleChanged: if (visible) Sessions.refreshProjectInfo()
    Component.onCompleted: if (visible) Sessions.refreshProjectInfo()
    Connections {
        target: Sessions
        function onCurrentChanged() { if (root.visible) Sessions.refreshProjectInfo() }
        function onRunningChanged() { if (root.visible && !Sessions.running) Sessions.refreshProjectInfo() }
    }
    Timer { interval: 5000; repeat: true; running: root.visible; onTriggered: Sessions.refreshProjectInfo() }

    // A section title: muted, sentence case, with an optional figure on the right.
    component SectionHead: RowLayout {
        property alias text: headLabel.text
        property alias trailing: trailingLabel.text
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceXl
        spacing: Theme.spaceSm
        SxLabel { id: headLabel; secondary: true; Layout.fillWidth: true }
        SxLabel {
            id: trailingLabel
            visible: text.length > 0
            textFormat: Text.StyledText
            font.pixelSize: Theme.fontSizeSm
            font.features: { "tnum": 1 }
            muted: true
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        visible: root.page === ""
        contentHeight: content.implicitHeight + 2 * Theme.spaceLg
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        T.ScrollBar.vertical: SxScrollBar {}
        ColumnLayout {
            id: content
            x: Theme.spaceLg
            y: Theme.spaceLg
            width: flick.width - 2 * Theme.spaceLg
            spacing: Theme.spaceSm

            // --- Project: folder and branch ---------------------------------------------
            // Each row has its icon in one column (x = spaceXs) and its text in the next.
            RowLayout {
                visible: root.hasProject
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxProjectIcon {
                    Layout.leftMargin: Theme.spaceXs
                    Layout.alignment: Qt.AlignTop
                    // Centred on the name's line.
                    Layout.topMargin: Math.max(0, Math.round((projectName.implicitHeight - height) / 2))
                    project: root.info.name || ""
                    size: Theme.sizeIconSm
                    active: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    SxLabel {
                        id: projectName
                        Layout.fillWidth: true
                        text: Workspace.projectLabel(root.info.name || "")
                        font.weight: Theme.fontWeightMedium
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        id: pathLabel
                        Layout.fillWidth: true
                        text: root.info.path || ""
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        elide: Text.ElideMiddle
                        HoverHandler { id: pathHover }
                        SxToolTip { visible: pathHover.hovered && pathLabel.truncated; text: pathLabel.text }
                    }
                }
            }
            RowLayout {
                visible: root.hasProject
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceXs
                spacing: Theme.spaceSm
                SxIcon { Layout.leftMargin: Theme.spaceXs; name: "git-branch"; size: Theme.sizeIconSm; color: Theme.textMuted }
                SxLabel {
                    text: root.info.isRepo === false ? qsTr("Not a git repository")
                        : root.info.isRepo ? (root.info.branch || qsTr("detached HEAD")) : "…"
                    mono: root.info.isRepo === true && (root.info.branch || "").length > 0
                    font.pixelSize: Theme.fontSizeSm
                    color: root.info.isRepo ? Theme.textPrimary : Theme.textMuted
                }
                SxLabel {
                    visible: (root.info.upstream || "").length > 0
                    text: (root.info.ahead > 0 ? "↑" + root.info.ahead + " " : "")
                        + (root.info.behind > 0 ? "↓" + root.info.behind + " " : "")
                        + root.info.upstream
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Item { Layout.fillWidth: true; visible: (root.info.upstream || "").length === 0 }
            }

            // --- Changes: only the lines added and removed; a click lists the files -------
            T.AbstractButton {
                id: changesRow
                visible: root.info.isRepo === true
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceLg
                implicitHeight: Theme.sizeControlMd
                hoverEnabled: true
                enabled: root.files.length > 0
                onClicked: root.page = "changes"
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: changesRow.hovered ? Theme.bgHover : "transparent"
                }
                contentItem: RowLayout {
                    spacing: Theme.spaceSm
                    SxIcon {
                        Layout.leftMargin: Theme.spaceXs
                        name: "file-diff"
                        size: Theme.sizeIconSm
                        color: Theme.textMuted
                    }
                    SxLabel {
                        visible: root.files.length > 0
                        text: root.diffText(root.info.added || 0, root.info.removed || 0) || qsTr("no line changes")
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Theme.fontWeightMedium
                        font.features: { "tnum": 1 }
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: root.files.length === 0 ? qsTr("No changes since the last commit")
                            : root.files.length === 1 ? qsTr("in 1 file") : qsTr("in %1 files").arg(root.files.length)
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                        elide: Text.ElideRight
                    }
                    SxIcon {
                        Layout.rightMargin: Theme.spaceXs
                        visible: changesRow.enabled
                        name: "chevron-right"
                        size: Theme.sizeIconSm
                        color: changesRow.hovered ? Theme.textSecondary : Theme.textMuted
                    }
                }
            }

            // --- Context window: how full it is at a glance; the details unfold below -----
            T.AbstractButton {
                id: contextHead
                visible: root.hasContext
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceXl - Theme.spaceXs
                implicitHeight: Theme.sizeControlSm + 2
                hoverEnabled: true
                onClicked: root.contextOpen = !root.contextOpen
                readonly property real fraction: root.contextUsed >= 0 && root.contextWindow > 0 ? Math.min(1, root.contextUsed / root.contextWindow) : -1
                // The hover fill reaches a little past the text, which stays in line with the
                // other section titles.
                background: Rectangle {
                    x: -Theme.spaceXs
                    width: parent.width + 2 * Theme.spaceXs
                    radius: Theme.radiusSm
                    color: contextHead.hovered ? Theme.bgHover : "transparent"
                }
                contentItem: RowLayout {
                    spacing: Theme.spaceSm
                    SxLabel {
                        Layout.fillWidth: true
                        text: qsTr("Context window")
                        color: contextHead.hovered ? Theme.textPrimary : Theme.textSecondary
                    }
                    SxProgressRing {
                        visible: contextHead.fraction >= 0
                        size: 12
                        thickness: 2
                        value: contextHead.fraction
                    }
                    SxLabel {
                        text: root.contextUsed < 0 ? qsTr("nothing sent yet")
                            : contextHead.fraction >= 0
                              ? qsTr("%1 · %2 of %3").arg(contextHead.fraction > 0 && contextHead.fraction < 0.01 ? "<1%" : Math.round(contextHead.fraction * 100) + "%")
                                                       .arg(root.count(root.contextUsed)).arg(root.count(root.contextWindow))
                            : root.count(root.contextUsed)
                        font.pixelSize: Theme.fontSizeSm
                        font.features: { "tnum": 1 }
                        color: contextHead.fraction >= 0.95 ? Theme.danger : contextHead.fraction >= 0.8 ? Theme.warning : Theme.textMuted
                    }
                    SxIcon {
                        name: "chevron-down"
                        size: Theme.sizeIconSm
                        color: contextHead.hovered ? Theme.textSecondary : Theme.textMuted
                        rotation: root.contextOpen ? 180 : 0
                        Behavior on rotation { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                    }
                }
            }
            ContextDetail {
                visible: root.hasContext && root.contextOpen
                showTitle: false
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceXs
                Layout.bottomMargin: Theme.spaceSm
            }

            // --- Subagents: the main agent's helpers, with the same controls it has ---------
            SectionHead {
                visible: root.agents.length > 0
                text: qsTr("Subagents")
                trailing: {
                    const live = root.agents.filter(a => a.state === "running" || a.state === "pausing").length
                    return live > 0 ? qsTr("%1 running").arg(live) : ""
                }
            }
            Repeater {
                model: root.agents
                delegate: AgentRow {
                    required property var modelData
                    agent: modelData
                    Layout.fillWidth: true
                    open: root.openAgent === modelData.id
                    renaming: root.renamingAgent === modelData.id
                    onOpenToggled: root.openAgent = open ? "" : modelData.id
                    onRenamingSet: (on) => root.renamingAgent = on ? modelData.id : ""
                }
            }

            // --- Memory: the instruction files sent with every request ----------------------
            SectionHead {
                visible: root.memory.length > 0
                text: qsTr("Memory")
                trailing: qsTr("read every request")
            }
            Repeater {
                model: root.memory
                delegate: T.AbstractButton {
                    id: memRow
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: Theme.sizeControlSm + 2
                    hoverEnabled: true
                    onClicked: Workspace.openFile(modelData.path)
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: memRow.hovered ? Theme.bgHover : "transparent"
                    }
                    contentItem: RowLayout {
                        spacing: Theme.spaceSm
                        SxIcon {
                            Layout.leftMargin: Theme.spaceXs
                            name: "file-text"
                            size: Theme.sizeIconSm
                            color: Theme.textMuted
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            text: memRow.modelData.name
                            font.pixelSize: Theme.fontSizeSm
                            color: memRow.hovered ? Theme.textPrimary : Theme.textSecondary
                        }
                        SxLabel {
                            Layout.rightMargin: Theme.spaceXs
                            text: root.size(memRow.modelData.bytes) + (memRow.modelData.cut ? " · " + qsTr("cut") : "")
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                        }
                    }
                }
            }

            // --- Hooks: the user's commands at points of the agent's work. The project's own
            // run only once approved (they come with the repository). ---------------------------
            SectionHead {
                visible: root.hookList.length > 0
                text: qsTr("Hooks")
                trailing: root.hooksInfo.pending ? "" : root.hookList.length === 1 ? qsTr("1 active") : qsTr("%1 active").arg(root.hookList.length)
            }
            // The project's hooks wait, said quietly like an MCP server that waits.
            RowLayout {
                visible: root.hooksInfo.pending === true
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxLabel {
                    Layout.fillWidth: true
                    text: root.hooksInfo.projectCount === 1 ? qsTr("The project's hook needs approval")
                                                            : qsTr("The project's %n hooks need approval", "", root.hooksInfo.projectCount || 0)
                    color: Theme.warning
                    font.pixelSize: Theme.fontSizeSm
                    elide: Text.ElideRight
                    HoverHandler { id: pendingHover }
                    SxToolTip {
                        visible: pendingHover.hovered
                        text: qsTr("They come with the repository and run commands on your computer. Check them below first.")
                    }
                }
                SxButton {
                    text: qsTr("Allow")
                    variant: "primary"
                    implicitHeight: Theme.sizeControlSm
                    onClicked: Sessions.approveHooks()
                }
            }
            Repeater {
                model: root.hookList
                delegate: RowLayout {
                    id: hookRow
                    required property var modelData
                    readonly property bool waiting: modelData.scope === "project" && root.hooksInfo.pending === true
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.sizeControlSm + 2
                    spacing: Theme.spaceSm
                    SxIcon {
                        Layout.leftMargin: Theme.spaceXs
                        name: "zap"
                        size: Theme.sizeIconSm
                        color: hookRow.waiting ? Theme.textMuted : Theme.textSecondary
                    }
                    SxLabel {
                        text: hookRow.modelData.event + (hookRow.modelData.matcher.length > 0 && hookRow.modelData.matcher !== "*" ? " · " + hookRow.modelData.matcher : "")
                        font.pixelSize: Theme.fontSizeSm
                        color: hookRow.waiting ? Theme.textMuted : Theme.textSecondary
                    }
                    SxLabel {
                        id: hookCommand
                        Layout.fillWidth: true
                        text: hookRow.modelData.command
                        mono: true
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        elide: Text.ElideMiddle
                        HoverHandler { id: hookHover }
                        SxToolTip {
                            visible: hookHover.hovered
                            text: hookRow.modelData.command + "\n" + (hookRow.modelData.scope === "user" ? qsTr("Your settings") : qsTr("Project settings"))
                        }
                    }
                    SxLabel {
                        Layout.rightMargin: Theme.spaceXs
                        text: hookRow.modelData.scope === "user" ? qsTr("yours") : qsTr("project")
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                    }
                }
            }
            SxButton {
                visible: root.hooksInfo.approved === true
                variant: "ghost"
                implicitHeight: Theme.sizeControlSm
                text: qsTr("Stop the project's hooks")
                onClicked: Sessions.revokeHooks()
            }

            // Commands the agent runs in the background (dev servers, watchers, long builds).
            SxLabel {
                visible: root.background.length > 0
                Layout.topMargin: Theme.spaceXl
                text: qsTr("Background")
                secondary: true
            }
            Repeater {
                model: root.background
                delegate: RowLayout {
                    id: bgRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    Item {
                        implicitWidth: Theme.sizeIconSm
                        implicitHeight: Theme.sizeIconSm
                        SxSignalDot { anchors.centerIn: parent; visible: bgRow.modelData.running; size: Theme.spaceXs + Theme.spaceXxs }
                        SxIcon {
                            anchors.centerIn: parent
                            visible: !bgRow.modelData.running
                            name: bgRow.modelData.stopped ? "minus" : bgRow.modelData.exitCode === 0 ? "check" : "x"
                            size: Theme.sizeIconSm
                            color: bgRow.modelData.stopped || bgRow.modelData.exitCode === 0 ? Theme.textMuted : Theme.danger
                        }
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: bgRow.modelData.command
                        mono: true
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeSm
                        color: bgRow.modelData.running ? Theme.textPrimary : Theme.textSecondary
                    }
                    SxLabel {
                        visible: !bgRow.modelData.running
                        text: bgRow.modelData.stopped ? qsTr("stopped") : qsTr("exit %1").arg(bgRow.modelData.exitCode)
                        mono: true
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                    }
                    SxIconButton {
                        visible: bgRow.modelData.running
                        iconName: "x"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: qsTr("Stop %1").arg(bgRow.modelData.id)
                        onClicked: Sessions.stopBackground(bgRow.modelData.id)
                    }
                }
            }

            // MCP servers of the project: the user's and the project's .mcp.json. A project's
            // own servers wait for the user's approval (what would run is shown).
            RowLayout {
                visible: root.hasMcp
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceXl
                SxLabel { text: qsTr("MCP servers"); secondary: true; Layout.fillWidth: true }
                SxIconButton {
                    iconName: "pencil"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Edit .mcp.json")
                    onClicked: Mcp.openConfig("project")
                }
            }
            Repeater {
                model: root.hasMcp ? Mcp.configErrors : []
                delegate: SxLabel {
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    color: Theme.danger
                    font.pixelSize: Theme.fontSizeXs
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
            Repeater {
                model: root.mcpServers
                delegate: ColumnLayout {
                    id: mcpRow
                    required property var modelData
                    readonly property string state: modelData.state
                    readonly property bool asking: state === "pending" || state === "denied"
                    Layout.fillWidth: true
                    spacing: Theme.spaceXxs
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.sizeControlSm
                        spacing: Theme.spaceSm
                        Item {
                            implicitWidth: Theme.sizeIconSm
                            implicitHeight: Theme.sizeIconSm
                            SxSignalDot { anchors.centerIn: parent; visible: mcpRow.state === "starting" || mcpRow.state === "authorizing"; size: Theme.spaceXs + Theme.spaceXxs }
                            SxIcon {
                                anchors.centerIn: parent
                                visible: mcpRow.state !== "starting" && mcpRow.state !== "authorizing"
                                name: mcpRow.state === "failed" ? "x" : mcpRow.state === "auth" ? "key" : "plug"
                                size: Theme.sizeIconSm
                                color: mcpRow.state === "ready" ? Theme.textPrimary
                                     : mcpRow.state === "failed" ? Theme.danger
                                     : mcpRow.state === "auth" ? Theme.warning : Theme.textMuted
                            }
                        }
                        SxLabel {
                            text: mcpRow.modelData.name
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Theme.fontWeightMedium
                            color: mcpRow.state === "ready" ? Theme.textPrimary : Theme.textSecondary
                            elide: Text.ElideRight
                            // Own width, not a share of the row's: that fed back into the layout.
                            Layout.preferredWidth: implicitWidth
                            Layout.minimumWidth: Math.min(implicitWidth, 64)
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 0
                            Layout.minimumWidth: 0
                            text: mcpRow.state === "ready" ? qsTr("%n tools", "", mcpRow.modelData.toolCount || 0)
                                : mcpRow.state === "starting" ? qsTr("Starting…")
                                : mcpRow.state === "pending" ? qsTr("Needs approval")
                                : mcpRow.state === "denied" ? qsTr("Blocked")
                                : mcpRow.state === "auth" ? qsTr("Sign-in required")
                                : mcpRow.state === "authorizing" ? qsTr("Waiting for the browser…")
                                : mcpRow.state === "failed" ? qsTr("Failed") : qsTr("Stopped")
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            elide: Text.ElideRight
                            HoverHandler { id: toolsHover }
                            SxToolTip {
                                visible: toolsHover.hovered && mcpRow.state === "ready" && mcpRow.modelData.toolCount > 0
                                text: mcpRow.modelData.tools.join(", ")
                            }
                        }
                        SxButton {
                            visible: mcpRow.state === "auth"
                            text: qsTr("Sign in")
                            variant: "primary"
                            implicitHeight: Theme.sizeControlSm
                            onClicked: Mcp.signIn(mcpRow.modelData.name)
                        }
                        SxButton {
                            visible: mcpRow.state === "authorizing"
                            text: qsTr("Cancel")
                            implicitHeight: Theme.sizeControlSm
                            onClicked: Mcp.cancelSignIn(mcpRow.modelData.name)
                        }
                        SxIconButton {
                            visible: !mcpRow.asking && mcpRow.state !== "auth" && mcpRow.state !== "authorizing"
                            iconName: "rotate-ccw"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Restart %1").arg(mcpRow.modelData.name)
                            onClicked: Mcp.restart(mcpRow.modelData.name)
                        }
                    }
                    // What runs: shown before approving, and with every failure.
                    SxLabel {
                        readonly property bool problem: (mcpRow.state === "failed" || mcpRow.state === "auth")
                                                        && mcpRow.modelData.error.length > 0
                        visible: mcpRow.asking || mcpRow.state === "failed" || problem
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.sizeIconSm + Theme.spaceSm
                        text: problem ? mcpRow.modelData.error : mcpRow.modelData.summary
                        mono: !problem
                        color: problem ? Theme.danger : Theme.textMuted
                        font.pixelSize: Theme.fontSizeXs
                        wrapMode: Text.WrapAnywhere
                        elide: Text.ElideNone
                        maximumLineCount: 3
                    }
                    RowLayout {
                        visible: mcpRow.asking
                        Layout.leftMargin: Theme.sizeIconSm + Theme.spaceSm
                        Layout.topMargin: Theme.spaceXxs
                        spacing: Theme.spaceXs
                        SxButton {
                            text: qsTr("Allow")
                            variant: "primary"
                            implicitHeight: Theme.sizeControlSm
                            onClicked: Mcp.approve(mcpRow.modelData.name)
                        }
                        SxButton {
                            visible: mcpRow.state === "pending"
                            text: qsTr("Block")
                            implicitHeight: Theme.sizeControlSm
                            onClicked: Mcp.deny(mcpRow.modelData.name)
                        }
                    }
                }
            }
        }
    }

    // The changed files as a diff, file under file; back to the overview at the top.
    ProjectDiffView {
        anchors.fill: parent
        visible: root.page === "changes"
        projectPath: root.info.path || ""
        changeKey: JSON.stringify(root.files) + (root.info.added || 0) + "/" + (root.info.removed || 0)
        onBack: root.page = ""
    }

    Column {
        anchors.centerIn: parent
        visible: !root.hasProject
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "info"; size: 20; color: Theme.textMuted }
        SxLabel {
            horizontalAlignment: Text.AlignHCenter
            width: parent.width
            topPadding: Theme.spaceXs
            font.weight: Theme.fontWeightMedium
            text: qsTr("Pick a project")
        }
        SxLabel {
            horizontalAlignment: Text.AlignHCenter
            width: parent.width
            text: qsTr("Its folder, git changes, context and agents show here.")
            muted: true
            wrapMode: Text.Wrap
        }
    }
}
