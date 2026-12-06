import QtQuick
import QtQuick.Layouts
import Skyrix

// One subagent in the Info panel: its state (signal dot while it works), task, agent and
// latest step or result; on hover the controls the main agent has too: pause / resume,
// stop, rename, open its conversation. The report opens below.
ColumnLayout {
    id: root
    property var agent: ({})
    readonly property string state: agent.state || ""
    readonly property bool live: state === "running" || state === "pausing" || state === "paused"
    // Kept by the panel per agent: rows are rebuilt whenever a subagent takes a step.
    property bool open: false
    property bool renaming: false
    signal openToggled()
    signal renamingSet(bool on)
    spacing: 0

    Item {
        Layout.fillWidth: true
        implicitHeight: Math.max(Theme.sizeControlMd + Theme.spaceXs, textCol.implicitHeight + Theme.spaceSm)
        HoverHandler { id: hover }
        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusSm
            color: hover.hovered && !root.renaming ? Theme.bgHover : "transparent"
        }
        MouseArea {
            anchors.fill: parent
            enabled: (root.agent.report || "").length > 0 && !root.renaming
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: root.openToggled()
        }
        // State mark, centred on the first line.
        Item {
            id: mark
            x: Theme.spaceXs
            y: Theme.spaceXs + Math.round((titleLabel.implicitHeight - height) / 2)
            width: Theme.sizeIconSm
            height: Theme.sizeIconSm
            SxSignalDot {
                anchors.centerIn: parent
                visible: root.state === "running" || root.state === "pausing"
                running: visible && !root.agent.waiting
                size: 8
            }
            SxIcon {
                anchors.centerIn: parent
                visible: !(root.state === "running" || root.state === "pausing")
                name: root.state === "paused" ? "pause" : root.state === "done" ? "check" : root.state === "stopped" ? "minus" : "x"
                size: Theme.sizeIconSm
                color: root.state === "failed" ? Theme.danger : root.state === "paused" ? Theme.warning : Theme.textMuted
            }
        }
        ColumnLayout {
            id: textCol
            x: mark.x + mark.width + Theme.spaceSm
            y: Theme.spaceXs
            width: parent.width - x - actions.width - Theme.spaceXs
            spacing: Theme.spaceXxs
            SxLabel {
                id: titleLabel
                visible: !root.renaming
                Layout.fillWidth: true
                text: root.agent.title || ""
                font.pixelSize: Theme.fontSizeSm
                color: root.live ? Theme.textPrimary : Theme.textSecondary
                elide: Text.ElideRight
            }
            SxTextField {
                id: renameField
                visible: root.renaming
                onVisibleChanged: if (visible) { forceActiveFocus(); selectAll() }
                Component.onCompleted: if (visible) { forceActiveFocus(); selectAll() }
                Layout.fillWidth: true
                implicitHeight: Theme.sizeControlSm
                text: root.agent.title || ""
                onAccepted: { Sessions.agentAction(root.agent.id, "rename", text); root.renamingSet(false) }
                Keys.onEscapePressed: root.renamingSet(false)
                onActiveFocusChanged: if (!activeFocus && root.renaming) root.renamingSet(false)
            }
            SxLabel {
                Layout.fillWidth: true
                // Who it is, then what it does now or how it ended.
                text: (root.agent.handle || "") + " · " + (root.agent.name || "") + " · "
                      + (root.agent.waiting ? qsTr("waits for your approval")
                         : root.state === "pausing" ? qsTr("pausing after this step")
                         : root.state === "paused" ? qsTr("paused")
                         : root.live ? (root.agent.lastStep || qsTr("starting"))
                         : (root.agent.meta || root.state))
                muted: !root.agent.waiting
                color: root.agent.waiting ? Theme.warning : Theme.textMuted
                font.pixelSize: Theme.fontSizeXs
                elide: Text.ElideRight
            }
        }
        Row {
            id: actions
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceXxs
            y: Theme.spaceXxs
            spacing: 0
            opacity: hover.hovered || root.renaming ? 1 : 0
            enabled: opacity > 0
            SxIconButton {
                visible: root.state === "running" || root.state === "paused" || root.state === "pausing"
                iconName: root.state === "running" ? "pause" : "play"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: root.state === "running" ? qsTr("Pause after this step") : qsTr("Resume")
                onClicked: Sessions.agentAction(root.agent.id, root.state === "running" ? "pause" : "resume")
            }
            SxIconButton {
                visible: root.live
                iconName: "x"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Stop")
                onClicked: Sessions.agentAction(root.agent.id, "stop")
            }
            SxIconButton {
                iconName: "pencil"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Rename")
                onClicked: root.renamingSet(true)
            }
            SxIconButton {
                iconName: "eye"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: root.live ? qsTr("Watch it work") : qsTr("Open its conversation")
                onClicked: Sessions.agentAction(root.agent.id, "open")
            }
        }
    }
    // Its report, as it came back to the main agent: Markdown (headings, bold, lists, code).
    MarkdownView {
        visible: root.open
        Layout.fillWidth: true
        Layout.leftMargin: Theme.spaceXs + Theme.sizeIconSm + Theme.spaceSm
        Layout.rightMargin: Theme.spaceXs
        Layout.bottomMargin: Theme.spaceSm
        markdown: root.open ? (root.agent.report || "") : ""
        fontSize: Theme.fontSizeSm
        textColor: Theme.textSecondary
        spacing: Theme.spaceSm
        compact: true
    }
}
