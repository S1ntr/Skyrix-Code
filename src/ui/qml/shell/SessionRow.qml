import QtQuick
import QtQuick.Templates as T
import Skyrix

// One session in the sidebar: title + relative time, agent underneath.
// A signal dot marks a session whose agent is currently working.
T.ItemDelegate {
    id: root
    property string title
    property string agent
    property string time
    property bool running: false
    property bool active: false

    implicitHeight: 46
    leftPadding: Theme.spaceSm + 2
    rightPadding: Theme.spaceSm + 2
    topPadding: Theme.spaceXs + 2
    bottomPadding: Theme.spaceXs + 2
    hoverEnabled: true

    contentItem: Item {
        SxLabel {
            id: titleLabel
            anchors.left: parent.left
            anchors.right: timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.top: parent.top
            text: root.title
            color: root.active ? Theme.textPrimary : Theme.textSecondary
            font.weight: root.active ? Theme.fontWeightMedium : Theme.fontWeightRegular
        }
        SxLabel {
            id: timeLabel
            anchors.right: parent.right
            anchors.baseline: titleLabel.baseline
            text: root.time
            muted: true
            font.pixelSize: Theme.fontSizeXs
        }
        Row {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            spacing: Theme.spaceXs + 2
            SxSignalDot {
                visible: root.running
                running: root.running
                size: 6
                anchors.verticalCenter: parent.verticalCenter
            }
            SxLabel {
                text: root.running ? root.agent + qsTr(" is working") : root.agent
                muted: !root.running
                secondary: root.running
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.active ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }
}
