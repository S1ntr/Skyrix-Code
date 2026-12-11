import QtQuick
import QtQuick.Templates as T
import Skyrix

// A tab in a side panel's header (terminals, files in the editor, pages): a quiet chip.
// The current one is a tonal fill; hover is instant (a row of tabs is a list). The close
// button's room is always reserved, so a tab never changes width under the pointer.
T.AbstractButton {
    id: root
    property string iconName: ""
    // An image instead of the icon once it has loaded (a page's favicon).
    property url iconSource: ""
    property bool current: false
    property bool dirty: false      // a dot where the close button sits
    property bool closable: true
    property int maxLabelWidth: 140
    signal closeRequested()

    implicitHeight: Theme.sizeControlSm + 2
    implicitWidth: row.implicitWidth + Theme.spaceSm + (closable ? Theme.spaceXxs : Theme.spaceSm)
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    Accessible.name: text

    contentItem: Item {
        Row {
            id: row
            x: Theme.spaceSm
            height: parent.height
            spacing: Theme.spaceXs + 2
            Image {
                id: favicon
                visible: status === Image.Ready
                anchors.verticalCenter: parent.verticalCenter
                width: 14; height: 14
                sourceSize: Qt.size(28, 28)
                source: root.iconSource
                asynchronous: true
                smooth: true
                mipmap: true
            }
            SxIcon {
                visible: root.iconName.length > 0 && !favicon.visible
                anchors.verticalCenter: parent.verticalCenter
                name: root.iconName
                size: 13
                color: root.current ? Theme.textPrimary : Theme.textMuted
            }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, root.maxLabelWidth)
                text: root.text
                textFormat: Text.PlainText // titles come from pages, files and shells
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSizeSm
                font.weight: root.current ? Theme.fontWeightMedium : Theme.fontWeightRegular
                color: root.current || root.hovered ? Theme.textPrimary : Theme.textSecondary
            }
            Item {
                visible: root.closable
                width: 18
                height: 18
                anchors.verticalCenter: parent.verticalCenter
                Rectangle {
                    anchors.centerIn: parent
                    visible: root.dirty && !root.hovered && !close.hovered
                    width: 6; height: 6; radius: 3
                    color: Theme.textSecondary
                }
                T.AbstractButton {
                    id: close
                    anchors.fill: parent
                    visible: root.hovered || hovered || (root.current && !root.dirty)
                    hoverEnabled: true
                    focusPolicy: Qt.NoFocus
                    onClicked: root.closeRequested()
                    Accessible.name: qsTr("Close")
                    contentItem: Item { SxIcon { anchors.centerIn: parent; name: "x"; size: Theme.sizeIconSm; color: close.hovered ? Theme.textPrimary : Theme.textMuted } }
                    background: Rectangle { radius: Theme.radiusXs; color: close.hovered ? Theme.bgHover : "transparent" }
                }
            }
        }
    }
    background: Rectangle {
        radius: Theme.radiusSm
        color: root.current ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
    }
}
