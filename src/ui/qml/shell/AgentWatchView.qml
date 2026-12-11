import QtQuick
import QtQuick.Layouts
import Skyrix

// A subagent watched live, in place of its session's view: what it does now (its tool
// calls, thinking and text as they stream), read only. The main agent talks to it; the
// user can pause or stop it and answer its approvals here. Back (or Esc) returns.
Item {
    id: root
    readonly property var agent: Sessions.watchedAgent
    readonly property string state: agent.state || ""
    readonly property bool live: state === "running" || state === "pausing" || state === "paused"
    readonly property bool working: agent.running === true

    Shortcut {
        sequence: "Escape"
        enabled: root.visible && !transcript.autoScroller.active // Esc ends autoscroll first
        onActivated: Sessions.watchAgent("")
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Who it is and how it is doing, with the controls the main agent has too.
        Item {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth + 2 * Theme.spaceXl
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredHeight: headRow.implicitHeight + 2 * Theme.spaceSm
            RowLayout {
                id: headRow
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.spaceXl
                width: parent.width - 2 * Theme.spaceXl
                spacing: Theme.spaceSm
                SxIconButton {
                    objectName: "watchBackButton"
                    Layout.alignment: Qt.AlignVCenter
                    iconName: "chevron-left"
                    tooltip: qsTr("Back to the session (Esc)")
                    onClicked: Sessions.watchAgent("")
                }
                Item {
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: Theme.sizeIconSm
                    implicitHeight: Theme.sizeIconSm
                    SxSignalDot {
                        anchors.centerIn: parent
                        visible: root.working && root.state !== "paused"
                        running: visible && !root.agent.waiting
                        size: 8
                    }
                    SxIcon {
                        anchors.centerIn: parent
                        visible: !(root.working && root.state !== "paused")
                        name: root.state === "paused" ? "pause" : root.state === "failed" ? "x"
                            : root.state === "stopped" ? "minus" : root.state === "" ? "bot" : "check"
                        size: Theme.sizeIconSm
                        color: root.state === "failed" ? Theme.danger : root.state === "paused" ? Theme.warning : Theme.textMuted
                    }
                }
                // Who it is (the breadcrumb names its task), then what it does now or how it
                // ended.
                SxLabel {
                    Layout.alignment: Qt.AlignVCenter
                    visible: text.length > 0
                    text: [root.agent.handle || "", root.agent.name || ""].filter(s => s.length > 0).join(" · ")
                    color: Theme.textSecondary
                    font.weight: Theme.fontWeightMedium
                }
                SxLabel {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    text: root.agent.waiting ? qsTr("waits for your approval")
                          : root.state === "pausing" ? qsTr("pausing after this step")
                          : root.state === "paused" ? qsTr("paused")
                          : root.live ? (root.agent.status || root.agent.lastStep || qsTr("starting"))
                          : (root.agent.meta || root.state)
                    color: root.agent.waiting ? Theme.warning : Theme.textMuted
                    elide: Text.ElideRight
                }
                SxIconButton {
                    Layout.alignment: Qt.AlignVCenter
                    visible: root.live
                    iconName: root.state === "running" ? "pause" : "play"
                    tooltip: root.state === "running" ? qsTr("Pause after this step") : qsTr("Resume")
                    onClicked: Sessions.agentAction(root.agent.id, root.state === "running" ? "pause" : "resume")
                }
                SxIconButton {
                    Layout.alignment: Qt.AlignVCenter
                    visible: root.live
                    iconName: "x"
                    tooltip: qsTr("Stop the subagent")
                    onClicked: Sessions.agentAction(root.agent.id, "stop")
                }
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        Transcript {
            id: transcript
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: Sessions.watchedTranscriptView
            readOnly: true
            running: root.working && root.state !== "paused"
            status: root.agent.status || root.agent.lastStep || ""
        }

        // Its approvals (they show in its session's view too).
        PermissionCard {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            // Only the subagent's own (the session's view shows the main agent's).
            request: Sessions.permissionRequest.session === root.agent.id ? Sessions.permissionRequest : ({})
            onAllow: Sessions.approve("once")
            onAllowSession: Sessions.approve("session")
            onDeny: Sessions.deny()
        }

        // In place of a composer: it takes its tasks from the main agent.
        SxLabel {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.topMargin: Theme.spaceSm
            Layout.bottomMargin: Theme.spaceLg
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Read only: the main agent gives the subagent its tasks. Esc goes back.")
            muted: true
            font.pixelSize: Theme.fontSizeSm
        }
    }
}
