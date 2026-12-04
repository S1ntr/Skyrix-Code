import QtQuick
import QtQuick.Templates as T
import Skyrix

// Segmented control. options: [{ id, label }]
Rectangle {
    id: root
    property var options: []
    property string currentId: ""
    signal picked(string id)

    implicitHeight: Theme.sizeControlMd
    implicitWidth: row.implicitWidth + 4
    radius: Theme.radiusSm + 1
    color: Theme.bgInput
    border.width: 1
    border.color: Theme.border

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 0
        Repeater {
            model: root.options
            delegate: T.AbstractButton {
                id: seg
                required property var modelData
                readonly property bool selected: root.currentId === modelData.id
                implicitHeight: root.height - 4
                implicitWidth: label.implicitWidth + 2 * Theme.spaceMd
                hoverEnabled: true
                onClicked: root.picked(modelData.id)
                contentItem: SxLabel {
                    id: label
                    text: seg.modelData.label
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: seg.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                    color: seg.selected || seg.hovered ? Theme.textPrimary : Theme.textSecondary
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: seg.selected ? Theme.bgActive : "transparent"
                    border.width: seg.selected ? 1 : 0
                    border.color: Theme.borderStrong
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
            }
        }
    }
}
