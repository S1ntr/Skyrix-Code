import QtQuick
import QtQuick.Templates as T
import Skyrix

T.ToolTip {
    id: root
    // Above every popup: Qt stacks a tooltip over the dialog it belongs to only when it finds
    // that dialog among its QObject parents, which a Repeater delegate does not have.
    z: 10000
    delay: 500
    timeout: 6000
    padding: Theme.spaceSm
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    // Centred under the control; flips above it when there is no room below
    // (status bar, composer). Margins keep it inside the window horizontally.
    x: parent ? Math.round((parent.width - implicitWidth) / 2) : 0
    y: parent ? parent.height + Theme.spaceXs : 0
    margins: Theme.spaceSm
    onAboutToShow: {
        if (!parent || !parent.Window.window) return
        const bottom = parent.mapToItem(null, 0, parent.height).y
        const fitsBelow = bottom + Theme.spaceXs + implicitHeight + Theme.spaceSm <= parent.Window.window.height
        y = fitsBelow ? parent.height + Theme.spaceXs : -implicitHeight - Theme.spaceXs
    }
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
