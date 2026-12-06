import QtQuick
import QtQuick.Templates as T
import Skyrix

// A dropdown field for settings: shows the choice, opens a list below it. `searchable`
// adds a search box on top (long lists such as languages); typing filters by label and
// `hint`, Up/Down move, Enter picks. options: [{ id, label, hint?, icon? }]
T.Button {
    id: root
    property var options: []
    property string currentId: ""
    property bool searchable: false
    property string searchPlaceholder: qsTr("Search")
    property string placeholder: ""
    property int popupHeight: 320
    signal picked(string id)

    property string query: ""
    readonly property var filtered: {
        const q = query.trim().toLowerCase()
        if (q.length === 0) return options
        return options.filter(o => o.label.toLowerCase().includes(q) || (o.hint || "").toLowerCase().includes(q)
                                   || String(o.id).toLowerCase() === q)
    }
    readonly property var current: {
        for (const o of options) if (o.id === currentId) return o
        return null
    }
    property int activeIndex: 0

    implicitHeight: Theme.sizeControlMd + 2
    implicitWidth: 260
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: current ? current.label : placeholder
    onClicked: pop.visible ? pop.close() : pop.open()

    contentItem: Item {
        SxIcon {
            id: lead
            visible: !!(root.current && root.current.icon)
            name: root.current && root.current.icon ? root.current.icon : ""
            size: Theme.sizeIconSm
            color: Theme.textSecondary
            anchors.left: parent.left
            anchors.leftMargin: Theme.spaceSm + 2
            anchors.verticalCenter: parent.verticalCenter
        }
        SxLabel {
            anchors.left: lead.visible ? lead.right : parent.left
            anchors.leftMargin: lead.visible ? Theme.spaceSm : Theme.spaceSm + 2
            anchors.right: chevron.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            text: root.current ? root.current.label : root.placeholder
            color: root.current ? Theme.textPrimary : Theme.textMuted
            font.pixelSize: Theme.fontSizeMd
        }
        SxIcon {
            id: chevron
            name: "chevron-down"
            size: 12
            color: Theme.textMuted
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceSm + 2
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    background: Rectangle {
        radius: Theme.radiusMd
        color: root.hovered || pop.visible ? Theme.bgHover : Theme.bgSurface
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.focusRing : pop.visible ? Theme.borderStrong : Theme.border
    }

    function pick(i) {
        const o = filtered[i]
        if (!o) return
        root.picked(o.id)
        pop.close()
    }
    function move(step) {
        if (filtered.length === 0) return
        activeIndex = Math.max(0, Math.min(filtered.length - 1, activeIndex + step))
        list.positionViewAtIndex(activeIndex, ListView.Contain)
    }

    T.Popup {
        id: pop
        property bool openUp: false
        function placeForOpen() {
            const w = root.Window.window
            if (!w) { openUp = false; return }
            const top = root.mapToItem(null, 0, 0).y
            const below = w.height - top - root.height
            openUp = below < height + Theme.spaceXl && top > below
        }
        y: openUp ? -height - Theme.spaceXs : root.height + Theme.spaceXs
        width: root.width
        height: Math.min(root.popupHeight, (root.searchable ? 40 + 1 : 0) + Math.max(1, root.options.length) * 32 + 2 * Theme.spaceXs)
        margins: Theme.spaceSm
        padding: 0
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
        onAboutToShow: {
            placeForOpen()
            root.query = ""
            search.text = ""
            const i = root.options.findIndex(o => o.id === root.currentId)
            root.activeIndex = Math.max(0, i)
            list.positionViewAtIndex(root.activeIndex, ListView.Center)
            if (root.searchable) search.forceActiveFocus()
            else list.forceActiveFocus()
        }
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

        contentItem: Item {
            SxTextField {
                id: search
                visible: root.searchable
                width: parent.width
                implicitHeight: root.searchable ? 40 : 0
                variant: "plain"
                iconName: "search"
                leftPadding: Theme.spaceSm + Theme.spaceMd + Theme.sizeIconSm + Theme.spaceMd
                placeholderText: root.searchPlaceholder
                onTextChanged: { root.query = text; root.activeIndex = 0; list.positionViewAtBeginning() }
                Keys.onDownPressed: root.move(1)
                Keys.onUpPressed: root.move(-1)
                Keys.onReturnPressed: root.pick(root.activeIndex)
                Keys.onEnterPressed: root.pick(root.activeIndex)
            }
            Rectangle { id: sep; visible: root.searchable; y: search.height; width: parent.width; height: 1; color: Theme.border }
            ListView {
                id: list
                y: root.searchable ? sep.y + 1 : 0
                width: parent.width
                height: parent.height - y
                topMargin: Theme.spaceXs
                bottomMargin: Theme.spaceXs
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.filtered
                currentIndex: root.activeIndex
                T.ScrollBar.vertical: SxScrollBar {}
                Keys.onDownPressed: root.move(1)
                Keys.onUpPressed: root.move(-1)
                Keys.onReturnPressed: root.pick(root.activeIndex)
                Keys.onEnterPressed: root.pick(root.activeIndex)
                delegate: T.ItemDelegate {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool selected: modelData.id === root.currentId
                    x: Theme.spaceXs
                    width: list.width - 2 * Theme.spaceXs
                    implicitHeight: 32
                    hoverEnabled: true
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceSm
                    onHoveredChanged: if (hovered) root.activeIndex = index
                    onClicked: root.pick(index)
                    contentItem: Item {
                        SxIcon {
                            id: rowIcon
                            visible: !!row.modelData.icon
                            name: row.modelData.icon || ""
                            size: Theme.sizeIconSm
                            color: Theme.textSecondary
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxLabel {
                            anchors.left: rowIcon.visible ? rowIcon.right : parent.left
                            anchors.leftMargin: rowIcon.visible ? Theme.spaceSm : 0
                            anchors.right: hint.left
                            anchors.rightMargin: Theme.spaceSm
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.modelData.label
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: row.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                        }
                        SxLabel {
                            id: hint
                            anchors.right: tick.left
                            anchors.rightMargin: Theme.spaceSm
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.modelData.hint || ""
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                        }
                        SxIcon {
                            id: tick
                            name: "check"
                            size: Theme.sizeIconSm
                            color: Theme.textPrimary
                            opacity: row.selected ? 1 : 0
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: row.index === root.activeIndex ? Theme.bgHover : "transparent"
                    }
                }
                SxLabel {
                    anchors.centerIn: parent
                    visible: root.filtered.length === 0
                    text: qsTr("Nothing matches “%1”").arg(root.query)
                    muted: true
                }
            }
        }
        background: SxPopupBackground { radius: Theme.radiusLg }
    }
}
