import QtQuick
import QtQuick.Templates as T
import Skyrix

// Ctrl/Cmd+K palette over the CommandRegistry (C++ `Commands` singleton).
T.Popup {
    id: root
    parent: T.Overlay.overlay
    readonly property real _top: Math.round(parent.height * 0.14)
    x: Math.round((parent.width - width) / 2)
    y: _top
    width: Math.min(600, parent.width - 2 * Theme.spaceXl)
    height: Math.min(contentColumn.implicitHeight, parent.height * 0.7)
    padding: 0
    margins: Theme.spaceSm
    modal: true
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    T.Overlay.modal: Rectangle { color: Theme.bgOverlay }

    onAboutToShow: {
        input.text = ""
        Commands.filter = ""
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
            NumberAnimation { property: "y"; from: root._top - 6; to: root._top; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    contentItem: Column {
        id: contentColumn

        SxTextField {
            id: input
            width: parent.width
            implicitHeight: 50
            variant: "plain"
            iconName: "search"
            leftPadding: Theme.spaceSm + Theme.spaceMd + Theme.sizeIconSm + Theme.spaceMd
            font.pixelSize: Theme.fontSizeXl - 1
            placeholderText: qsTr("Search commands")
            onTextChanged: { Commands.filter = text; list.currentIndex = 0 }
            Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
            Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
            Keys.onReturnPressed: root.accept()
            Keys.onEnterPressed: root.accept()
        }
        Rectangle { width: parent.width; height: 1; color: Theme.border }

        ListView {
            id: list
            width: parent.width
            height: Math.min(contentHeight + 2 * Theme.spaceSm, 380)
            topMargin: Theme.spaceSm
            bottomMargin: Theme.spaceSm
            clip: true
            model: Commands
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            keyNavigationEnabled: false
            visible: count > 0

            delegate: T.ItemDelegate {
                id: row
                required property int index
                required property string title
                required property string category
                required property string shortcut
                x: Theme.spaceSm
                width: ListView.view.width - 2 * Theme.spaceSm
                implicitHeight: 36
                hoverEnabled: true
                leftPadding: Theme.spaceMd
                rightPadding: Theme.spaceMd
                onHoveredChanged: if (hovered) list.currentIndex = index
                onClicked: { list.currentIndex = index; root.accept() }

                contentItem: Item {
                    SxLabel {
                        anchors.left: parent.left
                        anchors.right: cat.left
                        anchors.rightMargin: Theme.spaceMd
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.title
                        color: row.ListView.isCurrentItem ? Theme.textPrimary : Theme.textSecondary
                    }
                    SxLabel {
                        id: cat
                        anchors.right: keys.left
                        anchors.rightMargin: keys.visible ? Theme.spaceMd : 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.category
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxKeycap {
                        id: keys
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        sequence: row.shortcut
                        visible: row.shortcut.length > 0
                        width: visible ? implicitWidth : 0
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: row.ListView.isCurrentItem ? Theme.bgActive : "transparent"
                }
            }
        }

        SxLabel {
            visible: list.count === 0
            width: parent.width
            height: 64
            leftPadding: Theme.spaceLg + 2
            text: qsTr("No command matches “%1”").arg(input.text)
            muted: true
        }
    }

    background: SxPopupBackground { radius: Theme.radiusXl }
}
