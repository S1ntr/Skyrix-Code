import QtQuick
import QtQuick.Templates as T
import Skyrix

// Styled TreeView for any QAbstractItemModel (file explorer, sessions...).
// Model role "display" is shown; optional role "iconName" picks an SxIcon.
TreeView {
    id: root
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    selectionModel: ItemSelectionModel {}

    delegate: T.TreeViewDelegate {
        id: d
        implicitWidth: root.width
        implicitHeight: Theme.sizeControlSm + Theme.spaceXs
        indentation: Theme.spaceLg
        leftMargin: Theme.spaceSm
        hoverEnabled: true

        indicator: SxIcon {
            x: d.leftMargin + d.depth * d.indentation
            anchors.verticalCenter: parent.verticalCenter
            name: d.expanded ? "chevron-down" : "chevron-right"
            size: Theme.sizeIconSm
            visible: d.isTreeNode && d.hasChildren
        }

        contentItem: Row {
            spacing: Theme.spaceXs
            SxIcon {
                anchors.verticalCenter: parent.verticalCenter
                name: d.model.iconName !== undefined ? d.model.iconName : ""
                visible: name.length > 0
                size: Theme.sizeIconSm
            }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: d.model.display !== undefined ? d.model.display : ""
                color: d.current ? Theme.textPrimary : Theme.textSecondary
            }
        }
        leftPadding: d.leftMargin + (d.depth + 1) * d.indentation + Theme.spaceXs

        background: Rectangle {
            color: d.current ? Theme.bgActive : d.hovered ? Theme.bgHover : "transparent"
            radius: Theme.radiusSm
        }
    }
}
