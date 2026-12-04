import QtQuick
import QtQuick.Templates as T
import Skyrix

// Ctrl/Cmd+K palette over the CommandRegistry (C++ `Commands` singleton).
T.Popup {
    id: root
    parent: T.Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height * 0.12)
    width: Math.min(560, parent.width - 2 * Theme.spaceXl)
    height: Math.min(contentColumn.implicitHeight + topPadding + bottomPadding, parent.height * 0.7)
    padding: Theme.spaceSm
    modal: true
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    T.Overlay.modal: Rectangle { color: Theme.bgOverlay }

    onAboutToShow: {
        input.text = ""
        list.currentIndex = 0
        input.forceActiveFocus()
    }

    function accept() {
        const id = Commands.idAt(list.currentIndex)
        close()
        if (id.length > 0)
            Commands.trigger(id)
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast }
            NumberAnimation { property: "y"; from: root.parent.height * 0.12 - 8; to: root.parent.height * 0.12; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    contentItem: Column {
        id: contentColumn
        spacing: Theme.spaceSm

        SxTextField {
            id: input
            width: parent.width
            implicitHeight: Theme.sizeControlLg
            iconName: "search"
            placeholderText: qsTr("Type a command…")
            onTextChanged: { Commands.filter = text; list.currentIndex = 0 }
            Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
            Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
            Keys.onReturnPressed: root.accept()
            Keys.onEnterPressed: root.accept()
        }

        ListView {
            id: list
            width: parent.width
            height: Math.min(contentHeight, 360)
            clip: true
            model: Commands
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            keyNavigationEnabled: false

            delegate: T.ItemDelegate {
                id: row
                required property int index
                required property string title
                required property string category
                required property string shortcut
                width: ListView.view.width
                implicitHeight: Theme.sizeControlLg
                hoverEnabled: true
                leftPadding: Theme.spaceMd
                rightPadding: Theme.spaceMd
                onHoveredChanged: if (hovered) list.currentIndex = index
                onClicked: { list.currentIndex = index; root.accept() }

                contentItem: Item {
                    SxLabel {
                        id: cat
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.category + ":"
                        muted: true
                    }
                    SxLabel {
                        anchors.left: cat.right
                        anchors.leftMargin: Theme.spaceXs
                        anchors.right: sc.left
                        anchors.rightMargin: Theme.spaceSm
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.title
                    }
                    SxLabel {
                        id: sc
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.shortcut
                        muted: true
                        mono: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusMd
                    color: row.ListView.isCurrentItem ? Theme.bgActive : "transparent"
                }
            }
        }

        SxLabel {
            visible: list.count === 0
            width: parent.width
            height: Theme.sizeControlLg
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No matching commands")
            muted: true
        }
    }

    background: Rectangle {
        color: Theme.bgElevated
        radius: Theme.radiusXl
        border.width: 1
        border.color: Theme.borderStrong
    }
}
