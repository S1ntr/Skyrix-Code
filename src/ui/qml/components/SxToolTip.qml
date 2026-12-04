import QtQuick
import QtQuick.Templates as T
import Skyrix

T.ToolTip {
    id: root
    delay: 500
    timeout: 6000
    padding: Theme.spaceSm
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    x: parent ? (parent.width - implicitWidth) / 2 : 0
    y: parent ? parent.height + Theme.spaceXs : 0
    implicitWidth: Math.min(contentItem.implicitWidth + leftPadding + rightPadding, 360)
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent | T.Popup.CloseOnReleaseOutsideParent

    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    contentItem: SxLabel {
        text: root.text
        font.pixelSize: Theme.fontSizeSm
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    background: Rectangle {
        color: Theme.bgElevated
        radius: Theme.radiusSm
        border.width: 1
        border.color: Theme.borderStrong
    }
}
