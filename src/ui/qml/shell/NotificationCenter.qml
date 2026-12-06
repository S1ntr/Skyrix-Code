import QtQuick
import QtQuick.Templates as T
import Skyrix

// The status bar bell's popover: every toast and notice of this run, newest first. A notice
// whose action was not answered keeps its button here. Clear all, or one with its ×.
T.Popup {
    id: root
    required property SxToastHost host
    readonly property var history: host.history
    // Closed by a press outside: the bell's own click that follows must not reopen it.
    property double closedAt: 0
    function toggle() {
        if (visible) close()
        else if (Date.now() - closedAt > 250) open()
    }
    onAboutToShow: { now = Date.now(); host.centerOpen = true }
    onClosed: { closedAt = Date.now(); host.centerOpen = false }

    // Relative times stay current while open.
    property double now: Date.now()
    Timer { interval: 30000; repeat: true; running: root.visible; onTriggered: root.now = Date.now() }
    function when(t) {
        const min = Math.floor((now - t) / 60000)
        if (min < 1) return qsTr("now")
        if (min < 60) return qsTr("%1 min").arg(min)
        const d = new Date(t), today = new Date(now)
        return d.toDateString() === today.toDateString() ? Qt.formatTime(d, "HH:mm")
                                                         : Qt.formatDateTime(d, "d. M. HH:mm")
    }

    width: 380
    transformOrigin: T.Popup.BottomRight
    readonly property int headerHeight: 44
    readonly property int maxListHeight: 420
    height: headerHeight + 1 + (list.count === 0 ? empty.implicitHeight
                                                 : Math.min(maxListHeight, list.contentHeight + 2 * Theme.spaceXs))
    padding: 0
    modal: false
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast }
            // Not `y`: animating it would replace the placement binding.
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    background: SxPopupBackground {}

    contentItem: Item {
        Item {
            id: header
            width: parent.width
            height: root.headerHeight
            SxLabel {
                id: title
                text: qsTr("Notifications")
                font.weight: Theme.fontWeightSemibold
                anchors { left: parent.left; leftMargin: Theme.spaceLg; verticalCenter: parent.verticalCenter }
            }
            SxLabel {
                visible: list.count > 0
                text: list.count
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.features: { "tnum": 1 }
                anchors { left: title.right; leftMargin: Theme.spaceSm; verticalCenter: parent.verticalCenter }
            }
            Row {
                anchors { right: parent.right; rightMargin: Theme.spaceSm; verticalCenter: parent.verticalCenter }
                spacing: Theme.spaceXxs
                SxButton {
                    visible: list.count > 0
                    variant: "ghost"
                    text: qsTr("Clear all")
                    implicitHeight: Theme.sizeControlSm
                    font.pixelSize: Theme.fontSizeSm
                    onClicked: { root.host.clearHistory(); root.close() }
                }
                SxIconButton {
                    iconName: "x"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Close")
                    onClicked: root.close()
                }
            }
        }
        Rectangle { id: rule; y: header.height; width: parent.width; height: 1; color: Theme.border }

        // Nothing yet.
        Column {
            id: empty
            visible: list.count === 0
            y: rule.y + 1
            width: parent.width
            topPadding: Theme.spaceXl
            bottomPadding: Theme.spaceXl
            spacing: Theme.spaceSm
            SxIcon { name: "bell"; size: 20; color: Theme.textMuted; anchors.horizontalCenter: parent.horizontalCenter }
            SxLabel {
                text: qsTr("No notifications")
                font.weight: Theme.fontWeightMedium
                anchors.horizontalCenter: parent.horizontalCenter
            }
            SxLabel {
                width: parent.width - 2 * Theme.spaceXl
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                secondary: true
                font.pixelSize: Theme.fontSizeSm
                text: qsTr("Messages from Skyrix Code show up here.")
                anchors.horizontalCenter: parent.horizontalCenter
            }
        }

        ListView {
            id: list
            visible: count > 0
            anchors { fill: parent; topMargin: rule.y + 1 }
            topMargin: Theme.spaceXs
            bottomMargin: Theme.spaceXs
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.history
            T.ScrollBar.vertical: SxScrollBar {}
            delegate: Item {
                id: entry
                required property int index
                required property string title
                required property string text
                required property string kind
                required property double time
                required property string actionText
                required property string actionId
                required property bool pending
                readonly property color kindColor: kind === "success" ? Theme.success
                                                 : kind === "warning" ? Theme.warning
                                                 : kind === "danger" ? Theme.danger : Theme.info
                width: ListView.view.width
                height: body.implicitHeight + 2 * Theme.spaceSm

                HoverHandler { id: hover }
                Rectangle {
                    anchors { fill: parent; leftMargin: Theme.spaceXs; rightMargin: Theme.spaceXs }
                    radius: Theme.radiusSm
                    color: hover.hovered ? Theme.bgHover : "transparent"
                }
                // Kind, beside the first line.
                Rectangle {
                    x: Theme.spaceLg
                    y: Theme.spaceSm + Math.round((firstLine.implicitHeight - height) / 2)
                    width: 6; height: 6; radius: 3
                    color: entry.kindColor
                }
                Column {
                    id: body
                    x: Theme.spaceLg + 6 + Theme.spaceMd
                    y: Theme.spaceSm
                    width: entry.width - x - Theme.spaceSm - side.width - Theme.spaceSm
                    spacing: Theme.spaceXxs
                    SxLabel {
                        id: firstLine
                        width: parent.width
                        text: entry.title.length > 0 ? entry.title : entry.text
                        font.weight: entry.title.length > 0 ? Theme.fontWeightMedium : Theme.fontWeightRegular
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel {
                        visible: entry.title.length > 0
                        width: parent.width
                        text: entry.text
                        secondary: true
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    Row {
                        visible: entry.pending && entry.actionText.length > 0
                        topPadding: Theme.spaceXs
                        spacing: Theme.spaceSm
                        SxButton {
                            text: entry.actionText
                            variant: "primary"
                            implicitHeight: Theme.sizeControlSm
                            font.pixelSize: Theme.fontSizeSm
                            onClicked: { root.host.answer(entry.actionId, true); root.close() }
                        }
                    }
                }
                // Time, or × to remove it while hovered.
                Item {
                    id: side
                    anchors { right: parent.right; rightMargin: Theme.spaceSm; top: parent.top; topMargin: Theme.spaceSm - 3 }
                    width: Math.max(stamp.implicitWidth, Theme.sizeControlSm - 2)
                    height: Theme.sizeControlSm - 2
                    SxLabel {
                        id: stamp
                        visible: !hover.hovered
                        anchors { right: parent.right; rightMargin: Theme.spaceXs; verticalCenter: parent.verticalCenter }
                        text: root.when(entry.time)
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        font.features: { "tnum": 1 }
                    }
                    SxIconButton {
                        visible: hover.hovered
                        anchors.right: parent.right
                        iconName: "x"
                        size: Theme.sizeControlSm - 2
                        iconSize: 12
                        tooltip: qsTr("Remove")
                        onClicked: root.host.removeAt(entry.index)
                    }
                }
            }
        }
    }
}
