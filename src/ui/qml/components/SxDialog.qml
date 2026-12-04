import QtQuick
import QtQuick.Templates as T
import Skyrix

// Modal dialog. Set `title`, put body in default content, actions in `footerActions`.
T.Dialog {
    id: root
    default property alias body: bodyColumn.data
    property alias footerActions: footerRow.data

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(480, parent ? parent.width - 2 * Theme.spaceXl : 480)
    // Templates popups have no implicit size: without an explicit height the
    // background collapses to zero and the footer lands above the title.
    // (implicit, not height: the popup clamps its height to the window margins.)
    // Same formula as the Basic style's Dialog (contentHeight follows the content's
    // implicit height), which avoids layout feedback while the window resizes.
    implicitHeight: contentHeight + topPadding + bottomPadding + implicitHeaderHeight
                    + implicitFooterHeight
    spacing: 0
    margins: Theme.spaceXl
    padding: Theme.spaceXl
    topPadding: dlgHeader.visible ? Theme.spaceMd : Theme.spaceXl
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    T.Overlay.modal: Rectangle {
        color: Theme.bgOverlay
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }
    }

    header: SxLabel {
        id: dlgHeader
        text: root.title
        visible: root.title.length > 0
        font.pixelSize: Theme.fontSizeXl
        font.weight: Theme.fontWeightSemibold
        leftPadding: Theme.spaceXl
        rightPadding: Theme.spaceXl
        topPadding: Theme.spaceXl
    }

    contentItem: Column {
        id: bodyColumn
        spacing: Theme.spaceMd
        clip: true
    }

    footer: Item {
        id: dlgFooter
        implicitHeight: footerRow.children.length > 0 ? footerRow.implicitHeight + Theme.spaceXl : 0
        Row {
            id: footerRow
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceXl
            anchors.top: parent.top
            spacing: Theme.spaceSm
        }
    }

    background: SxPopupBackground { radius: Theme.radiusXl }
}
