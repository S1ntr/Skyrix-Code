import QtQuick
import QtQuick.Templates as T
import Skyrix

// Underline-style tab bar. Children: SxTabButton.
T.TabBar {
    id: root
    implicitWidth: Math.max(implicitBackgroundWidth, contentWidth + leftPadding + rightPadding)
    implicitHeight: Theme.sizeControlLg
    spacing: Theme.spaceXs

    contentItem: ListView {
        model: root.contentModel
        currentIndex: root.currentIndex
        spacing: root.spacing
        orientation: ListView.Horizontal
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.AutoFlickIfNeeded
        snapMode: ListView.SnapToItem
        highlightMoveDuration: Theme.motionNormal
        highlightResizeDuration: Theme.motionNormal
        highlightFollowsCurrentItem: true
        highlight: Item {
            z: 2
            Rectangle {
                height: 2
                width: parent.width
                anchors.bottom: parent.bottom
                color: Theme.accent
                radius: 1
            }
        }
    }

    background: Rectangle {
        color: "transparent"
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }
    }
}
