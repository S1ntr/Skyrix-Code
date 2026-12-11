import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Session header: the open session works in a sandbox (its own git worktree). Shows the
// change count; its menu applies the work to the project folder or discards it.
T.AbstractButton {
    id: root
    readonly property var info: Sessions.sandboxInfo
    readonly property bool preparing: info.preparing === true
    readonly property bool busy: info.busy === true
    readonly property int changes: info.changes === undefined ? -1 : info.changes
    readonly property bool idle: !Sessions.running && !busy

    visible: info.active === true || preparing
    enabled: !preparing
    hoverEnabled: true
    implicitHeight: Theme.sizeControlSm
    implicitWidth: row.implicitWidth + 2 * Theme.spaceSm
    Accessible.name: qsTr("Sandbox")
    onClicked: {
        Sessions.refreshSandbox()
        menu.popup(0, height + Theme.spaceXs)
    }

    contentItem: RowLayout {
        id: row
        spacing: Theme.spaceXs
        SxIcon {
            name: "box"
            size: Theme.sizeIconSm
            color: Theme.accent
            Layout.alignment: Qt.AlignVCenter
        }
        SxLabel {
            text: root.preparing ? qsTr("Preparing sandbox…") : qsTr("Sandbox")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontSizeSm
            font.weight: Theme.fontWeightMedium
            Layout.alignment: Qt.AlignVCenter
        }
        // Change count: a quiet pill, absent while it is unknown or zero.
        Rectangle {
            visible: !root.preparing && root.changes > 0
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: Math.max(height, count.implicitWidth + 2 * Theme.spaceXs)
            implicitHeight: count.implicitHeight + 2
            radius: height / 2
            color: Theme.accentMuted
            SxLabel {
                id: count
                anchors.centerIn: parent
                text: root.changes
                color: Theme.accent
                font.pixelSize: Theme.fontSizeXs
                font.weight: Theme.fontWeightSemibold
            }
        }
        SxIcon {
            visible: !root.preparing
            name: "chevron-down"
            size: Theme.sizeIconSm - 2
            color: Theme.textMuted
            Layout.alignment: Qt.AlignVCenter
        }
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: root.down ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        border.width: 1
        border.color: root.visualFocus ? Theme.focusRing : Theme.border
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }

    SxToolTip {
        visible: root.hovered && !menu.visible
        text: root.preparing
              ? qsTr("Creating the sandbox: a separate copy of the project on its own branch.")
              : qsTr("The agent works in its own copy of the project on branch %1. Your folder changes only when you apply its work.").arg(root.info.branch || "")
    }

    SxMenu {
        id: menu
        SxMenuItem {
            enabled: false
            iconName: "git-branch"
            text: root.changes < 0 ? (root.info.branch || "")
                  : qsTr("%1 · %n changed file(s)", "", root.changes).arg(root.info.branch || "")
        }
        SxMenuSeparator {}
        SxMenuItem {
            iconName: "check"
            text: qsTr("Apply changes to project")
            enabled: root.idle && root.changes !== 0
            onTriggered: Sessions.applySandbox()
        }
        SxMenuItem {
            iconName: "trash"
            text: qsTr("Discard sandbox…")
            destructive: true
            enabled: root.idle
            onTriggered: discard.open()
        }
    }

    SxDialog {
        id: discard
        title: qsTr("Discard sandbox?")
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: qsTr("The sandbox and everything the agent changed in it that you have not applied will be deleted. Your project folder is not touched. The session continues in the project folder.")
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: discard.close() },
            SxButton {
                text: qsTr("Discard")
                variant: "danger"
                onClicked: { Sessions.discardSandbox(); discard.close() }
            }
        ]
    }
}
