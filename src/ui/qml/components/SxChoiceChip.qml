import QtQuick
import QtQuick.Templates as T
import Skyrix

// Compact chip showing the current choice; opens a popover listing options
// with a one-line explanation each. options: [{ id, label, hint, icon? }]; an option's
// icon replaces `iconName` on the chip while it is the choice, and leads its row.
T.Button {
    id: root
    property string iconName: ""
    property string title: ""        // popover heading, e.g. "Thinking"
    property var options: []
    property string currentId: ""
    property bool mono: false
    // Icon only (narrow composer); the popover and tooltip still name the choice.
    property bool compact: false
    signal picked(string id)

    readonly property string currentLabel: {
        for (const o of options) if (o.id === currentId) return o.label
        return currentId
    }
    readonly property string currentIcon: {
        for (const o of options) if (o.id === currentId && o.icon) return o.icon
        return iconName
    }
    readonly property bool optionIcons: options.some(o => !!o.icon)

    implicitHeight: Theme.sizeControlSm + 2
    implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceSm
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.name: title + ": " + currentLabel
    onClicked: pop.visible ? pop.close() : pop.open()

    contentItem: Item {
        Row {
            id: chipRow
            anchors.centerIn: parent
            spacing: Theme.spaceXs + 1
            SxIcon {
                visible: root.currentIcon.length > 0
                name: root.currentIcon
                size: Theme.sizeIconSm
                color: root.hovered || pop.visible ? Theme.textPrimary : Theme.textMuted
                anchors.verticalCenter: parent.verticalCenter
            }
            SxLabel {
                visible: !root.compact
                text: root.currentLabel
                mono: root.mono
                font.pixelSize: Theme.fontSizeSm
                color: root.hovered || pop.visible ? Theme.textPrimary : Theme.textSecondary
                anchors.verticalCenter: parent.verticalCenter
            }
            SxIcon {
                name: "chevron-down"
                size: 12
                color: Theme.textMuted
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    SxToolTip { visible: root.compact && root.hovered && !pop.visible; text: root.title + ": " + root.currentLabel }

    background: Rectangle {
        radius: Theme.radiusSm
        color: pop.visible ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focusRing
    }

    Connections { target: Workspace; function onDevOpen(what) { if (what === "chip:" + root.title.toLowerCase()) pop.open() } }

    T.Popup {
        id: pop
        // Decided when opening: mapToItem() is not a reactive binding.
        property bool openUp: false
        function placeForOpen() {
            const w = root.Window.window
            if (!w) { openUp = false; return }
            const top = root.mapToItem(null, 0, 0).y
            const below = w.height - top - root.height
            openUp = below < implicitHeight + Theme.spaceXl && top > below
        }
        y: openUp ? -height - Theme.spaceXs : root.height + Theme.spaceXs
        x: 0
        width: 280
        // Explicit size: a Popup sized only implicitly gave its background zero height.
        height: optionsCol.implicitHeight + 2 * Theme.spaceXs
        implicitHeight: height
        margins: Theme.spaceSm // stay inside the window
        padding: Theme.spaceXs
        focus: true
        onAboutToShow: placeForOpen()
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

        enter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast }
                NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            }
        }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

        contentItem: Column {
            id: optionsCol
            spacing: 0
            SxLabel {
                visible: root.title.length > 0
                text: root.title
                muted: true
                font.pixelSize: Theme.fontSizeXs
                font.weight: Theme.fontWeightMedium
                leftPadding: Theme.spaceSm + 2
                topPadding: Theme.spaceXs + 2
                bottomPadding: Theme.spaceXs + 2
            }
            Repeater {
                model: root.options
                delegate: T.ItemDelegate {
                    id: opt
                    required property var modelData
                    readonly property bool selected: modelData.id === root.currentId
                    width: 280 - 2 * Theme.spaceXs
                    implicitHeight: 44
                    hoverEnabled: true
                    leftPadding: Theme.spaceSm + 2
                    rightPadding: Theme.spaceSm + 2
                    onClicked: { root.picked(modelData.id); pop.close() }
                    contentItem: Item {
                        SxIcon {
                            id: optIcon
                            visible: root.optionIcons
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            name: opt.modelData.icon || ""
                            size: Theme.sizeIconSm
                            color: opt.selected ? Theme.textPrimary : Theme.textMuted
                        }
                        Column {
                            anchors.left: root.optionIcons ? optIcon.right : parent.left
                            anchors.leftMargin: root.optionIcons ? Theme.spaceSm + 2 : 0
                            anchors.right: check.left
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 1
                            SxLabel {
                                width: parent.width
                                text: opt.modelData.label
                                mono: root.mono
                                font.weight: opt.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                            }
                            SxLabel {
                                width: parent.width
                                text: opt.modelData.hint || ""
                                visible: text.length > 0
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                            }
                        }
                        SxIcon {
                            id: check
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            name: "check"
                            size: Theme.sizeIconSm
                            color: Theme.textPrimary
                            opacity: opt.selected ? 1 : 0
                        }
                    }
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: opt.hovered ? Theme.bgHover : "transparent"
                    }
                }
            }
        }
        background: SxPopupBackground { radius: Theme.radiusLg }
    }
}
