import QtQuick
import QtQuick.Templates as T
import Skyrix

T.MenuSeparator {
    implicitWidth: 180
    implicitHeight: Theme.spaceSm + 1
    // A hairline in the middle, not a band.
    topPadding: Theme.spaceSm / 2
    bottomPadding: Theme.spaceSm / 2
    leftPadding: Theme.spaceXs
    rightPadding: Theme.spaceXs
    contentItem: Rectangle {
        implicitHeight: 1
        color: Theme.border
    }
}
