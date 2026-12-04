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

    ColumnLayout {
        visible: Workspace.currentSessionId.length > 0 && root.tokens >= 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceLg
        spacing: Theme.spaceSm
        RowLayout {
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
            visible: root.known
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
    }

    Column {
        anchors.centerIn: parent
        visible: !(Workspace.currentSessionId.length > 0 && root.tokens >= 0)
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
