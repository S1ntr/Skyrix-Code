import QtQuick
import QtQuick.Templates as T
import Skyrix

// Session nested under its project. A thread line ties it to the project;
// a signal dot on that line means the agent is working right now.
T.ItemDelegate {
    id: root
    property string title
    property string agent
    property string time
    property bool running: false
    property bool active: false
    property bool last: false
    // x of the project's monogram centre, where the thread line runs.
    property real threadX: 26

    implicitHeight: Theme.sizeControlMd + 2
    leftPadding: threadX + Theme.spaceMd
    rightPadding: Theme.spaceSm
    hoverEnabled: true

    // Thread line
    Rectangle {
        x: root.threadX
        width: 1
        y: 0
        height: root.last ? parent.height / 2 : parent.height
        color: Theme.border
        z: 1
    }
    Rectangle {
        x: root.threadX
        y: parent.height / 2
        width: Theme.spaceSm - 1
        height: 1
        color: Theme.border
        visible: !root.running
        z: 1
    }
    SxSignalDot {
        visible: root.running
        running: root.running
        size: 7
        x: root.threadX - width / 2 + 0.5
        anchors.verticalCenter: parent.verticalCenter
        z: 2
    }

    contentItem: Item {
        SxLabel {
            anchors.left: parent.left
            anchors.right: timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            text: root.title
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textSecondary
            font.weight: root.active ? Theme.fontWeightMedium : Theme.fontWeightRegular
        }
        SxLabel {
            id: timeLabel
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: root.running ? qsTr("working") : root.time
            color: root.running ? Theme.accent : Theme.textMuted
            font.pixelSize: Theme.fontSizeXs
        }
    }

    background: Item {
        Rectangle {
            x: root.threadX + Theme.spaceSm + 2
            width: parent.width - x
            height: parent.height
            radius: Theme.radiusSm
            color: root.active ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
    }

    SxToolTip {
        visible: root.hovered
        text: root.running ? qsTr("Skyrix is working on this session (%1)").arg(root.agent) : root.agent
        delay: 900
    }
}
