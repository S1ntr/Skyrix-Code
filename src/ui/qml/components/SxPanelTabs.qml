import QtQuick
import Skyrix

// The tabs of a side panel's header with "+" right after the last one; scrolls
// sideways when they do not fit. `delegate` builds an SxPanelTab per model entry.
Item {
    id: root
    property alias model: repeater.model
    property alias delegate: repeater.delegate
    property string addTip: ""
    // Shown instead of the tabs when there are none.
    property string emptyTitle: ""
    property string emptyIcon: ""
    readonly property int count: repeater.count
    signal addRequested()
    implicitHeight: Theme.sizeControlSm + 2

    Flickable {
        id: flick
        visible: repeater.count > 0
        width: visible ? Math.min(parent.width - add.width - Theme.spaceXxs, row.implicitWidth) : empty.width
        height: root.implicitHeight
        anchors.verticalCenter: parent.verticalCenter
        contentWidth: row.implicitWidth
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Row {
            id: row
            height: parent.height
            spacing: Theme.spaceXxs
            Repeater { id: repeater }
        }
    }
    Row {
        id: empty
        visible: repeater.count === 0
        x: Theme.spaceSm
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spaceXs + 2
        SxIcon { anchors.verticalCenter: parent.verticalCenter; name: root.emptyIcon; size: 13; color: Theme.textMuted; visible: root.emptyIcon.length > 0 }
        SxLabel { anchors.verticalCenter: parent.verticalCenter; text: root.emptyTitle; font.weight: Theme.fontWeightMedium }
    }
    SxIconButton {
        id: add
        x: repeater.count > 0 ? flick.width + Theme.spaceXxs : empty.x + empty.width + Theme.spaceSm
        anchors.verticalCenter: parent.verticalCenter
        iconName: "plus"
        size: Theme.sizeControlSm + 2
        iconSize: Theme.sizeIconSm
        tooltip: root.addTip
        onClicked: root.addRequested()
    }
}
