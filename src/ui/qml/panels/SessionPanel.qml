import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Session: what is known about the open session, nothing estimated.
Item {
    id: root
    readonly property real tokens: Sessions.contextTokens
    readonly property real window: Sessions.contextWindow

    readonly property var background: Sessions.backgroundCommands
    readonly property bool hasContext: Workspace.currentSessionId.length > 0 && root.tokens >= 0
    readonly property var mcpServers: Mcp.servers
    readonly property bool hasMcp: mcpServers.length > 0 || Mcp.configErrors.length > 0

    Flickable {
        id: flick
        anchors.fill: parent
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
            ContextDetail {
                visible: root.hasContext
                Layout.fillWidth: true
            }

            // Commands the agent runs in the background (dev servers, watchers, long builds).
            SxLabel {
                visible: root.background.length > 0
                Layout.topMargin: root.hasContext ? Theme.spaceLg : 0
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
                Layout.topMargin: root.hasContext || root.background.length > 0 ? Theme.spaceLg : 0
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
                            SxSignalDot { anchors.centerIn: parent; visible: mcpRow.state === "starting"; size: Theme.spaceXs + Theme.spaceXxs }
                            SxIcon {
                                anchors.centerIn: parent
                                visible: mcpRow.state !== "starting"
                                name: mcpRow.state === "failed" ? "x" : "plug"
                                size: Theme.sizeIconSm
                                color: mcpRow.state === "ready" ? Theme.textPrimary
                                     : mcpRow.state === "failed" ? Theme.danger : Theme.textMuted
                            }
                        }
                        SxLabel {
                            text: mcpRow.modelData.name
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Theme.fontWeightMedium
                            color: mcpRow.state === "ready" ? Theme.textPrimary : Theme.textSecondary
                            elide: Text.ElideRight
                            Layout.maximumWidth: mcpRow.width * 0.6
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            text: mcpRow.state === "ready" ? (mcpRow.modelData.toolCount === 1 ? qsTr("1 tool") : qsTr("%1 tools").arg(mcpRow.modelData.toolCount))
                                : mcpRow.state === "starting" ? qsTr("Starting…")
                                : mcpRow.state === "pending" ? qsTr("Needs approval")
                                : mcpRow.state === "denied" ? qsTr("Blocked")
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
                        SxIconButton {
                            visible: !mcpRow.asking
                            iconName: "rotate-ccw"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Restart %1").arg(mcpRow.modelData.name)
                            onClicked: Mcp.restart(mcpRow.modelData.name)
                        }
                    }
                    // What runs: shown before approving, and with every failure.
                    SxLabel {
                        visible: mcpRow.asking || mcpRow.state === "failed"
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.sizeIconSm + Theme.spaceSm
                        text: mcpRow.state === "failed" && mcpRow.modelData.error.length > 0 ? mcpRow.modelData.error : mcpRow.modelData.summary
                        mono: mcpRow.state !== "failed"
                        color: mcpRow.state === "failed" ? Theme.danger : Theme.textMuted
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

    Column {
        anchors.centerIn: parent
        visible: !root.hasContext && root.background.length === 0 && !root.hasMcp
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "activity"; size: 20; color: Theme.textMuted }
        SxLabel { horizontalAlignment: Text.AlignHCenter;
            width: parent.width
            topPadding: Theme.spaceXs
            font.weight: Theme.fontWeightMedium
            text: qsTr("No request in this session yet")
        }
    }
}
