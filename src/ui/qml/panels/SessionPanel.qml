import QtQuick
import QtQuick.Layouts
import Skyrix

// Side panel → Session: what is known about the open session, nothing estimated.
Item {
    id: root
    readonly property real tokens: Sessions.contextTokens
    readonly property real window: Sessions.contextWindow
    readonly property bool known: tokens >= 0 && window > 0
    readonly property real fraction: known ? Math.min(1, tokens / window) : 0
    function compact(n) { return n >= 1e6 ? (n / 1e6).toFixed(1) + "M" : n >= 1e3 ? Math.round(n / 1e3) + "k" : String(n) }

    readonly property var background: Sessions.backgroundCommands
    readonly property bool hasContext: Workspace.currentSessionId.length > 0 && root.tokens >= 0

    ColumnLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceLg
        spacing: Theme.spaceSm
        RowLayout {
            visible: root.hasContext
            Layout.fillWidth: true
            SxLabel { text: qsTr("Context window"); secondary: true; Layout.fillWidth: true }
            SxLabel {
                text: root.known ? qsTr("%1 / %2").arg(root.compact(root.tokens)).arg(root.compact(root.window))
                                 : root.compact(root.tokens)
                mono: true
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
        }
        Rectangle {
            visible: root.hasContext && root.known
            Layout.fillWidth: true
            height: 6
            radius: 3
            color: Theme.bgActive
            Rectangle {
                width: parent.width * root.fraction
                height: parent.height
                radius: 3
                color: root.fraction > 0.9 ? Theme.danger : root.fraction > 0.75 ? Theme.warning : Theme.textSecondary
            }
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
    }

    Column {
        anchors.centerIn: parent
        visible: !root.hasContext && root.background.length === 0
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
