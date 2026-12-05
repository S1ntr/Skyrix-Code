import QtQuick
import QtQuick.Layouts
import Skyrix

// Side panel: the open panels share it (Panels, C++, decides where each one sits).
// Every panel is created once and only positioned or hidden, so its state survives;
// the whole side panel is reparented between the SplitView slot and the drawer.
// Drag a panel by its header to put it beside, above or below another one.
Rectangle {
    id: root
    signal panelClicked(string panel) // an icon in the top bar
    signal hideRequested()
    color: Theme.bgApp

    // Divider from the chat: starts below the top bar (the bar's own line runs under the icons).
    Rectangle { y: Theme.sizeTitleBar; width: 1; height: parent.height - Theme.sizeTitleBar; color: Theme.border }

    // Top bar: the panel controls sit at the window's right edge (PanelCluster).
    PanelCluster {
        anchors.right: parent.right
        anchors.rightMargin: Theme.spaceSm
        y: (Theme.sizeTitleBar - height) / 2
        panelOpen: true
        onPanelClicked: (panel) => root.panelClicked(panel)
        onToggled: root.hideRequested()
    }
    Rectangle { y: Theme.sizeTitleBar; anchors.left: parent.left; anchors.right: parent.right; height: 1; color: Theme.border }

    Item {
        id: area
        anchors.fill: parent
        anchors.topMargin: Theme.sizeTitleBar + 1
        anchors.leftMargin: 1

        readonly property var geometry: {
            Panels.revision // re-evaluates on every layout change
            return Panels.arrange(Math.floor(width), Math.floor(height))
        }

        Frame {
            panel: "browser"; title: qsTr("Browser"); icon: "globe"
            BrowserPanel { anchors.fill: parent }
        }
        Frame {
            id: terminalFrame
            panel: "terminal"; title: qsTr("Terminal"); icon: "terminal"
            headerItem: terminalPanel.header
            TerminalPanel { id: terminalPanel; anchors.fill: parent; active: terminalFrame.visible }
        }
        Frame {
            id: filesFrame
            panel: "files"; title: qsTr("Files"); icon: "folder"
            refreshable: Files.root.length > 0
            onRefreshRequested: filesPanel.refresh()
            FilesPanel { id: filesPanel; anchors.fill: parent; active: filesFrame.visible }
        }
        Frame {
            panel: "editor"; title: qsTr("Editor"); icon: "file"
            headerItem: editorPanel.header
            EditorPanel { id: editorPanel; anchors.fill: parent }
        }
        Frame {
            panel: "session"; title: qsTr("Session"); icon: "activity"
            SessionPanel { anchors.fill: parent }
        }

        // Lines between panels, with a wider grab area. The model is a count: moving a
        // line must not recreate the one under the pointer.
        Repeater {
            model: area.geometry.handles.length
            delegate: Item {
                id: handle
                required property int index
                readonly property var info: area.geometry.handles[index] || ({ x: 0, y: 0, width: 0, height: 0, vertical: false, index: -1, id: "" })
                x: info.x; y: info.y; width: info.width; height: info.height
                z: 10
                Rectangle {
                    anchors.fill: parent
                    color: grab.pressed ? Theme.focusRing : grab.containsMouse ? Theme.borderStrong : Theme.border
                }
                MouseArea {
                    id: grab
                    anchors.centerIn: parent
                    width: handle.info.vertical ? 7 : parent.width
                    height: handle.info.vertical ? parent.height : 7
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: handle.info.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
                    onPositionChanged: (mouse) => {
                        if (!pressed) return
                        const p = mapToItem(area, mouse.x, mouse.y)
                        if (handle.info.vertical) Panels.resizeColumn(handle.info.index, p.x, area.width)
                        else Panels.resizeRow(handle.info.id, p.y, area.height)
                    }
                }
            }
        }

        // Where a dragged panel lands.
        Rectangle {
            id: dropMark
            opacity: 0.75
            property string target
            property string edge
            readonly property var cell: area.geometry.panels[target]
            visible: target.length > 0 && cell !== undefined
            z: 20
            x: visible ? cell.x + (edge === "right" ? cell.width / 2 : 0) + 4 : 0
            y: visible ? cell.y + (edge === "bottom" ? cell.height / 2 : 0) + 4 : 0
            width: visible ? cell.width / (edge === "left" || edge === "right" ? 2 : 1) - 8 : 0
            height: visible ? cell.height / (edge === "top" || edge === "bottom" ? 2 : 1) - 8 : 0
            radius: Theme.radiusMd
            color: Theme.accentMuted
            border.width: 1
            border.color: Theme.focusRing
            function follow(panel, p) {
                for (const id in area.geometry.panels) {
                    const c = area.geometry.panels[id]
                    if (id === panel || p.x < c.x || p.y < c.y || p.x >= c.x + c.width || p.y >= c.y + c.height) continue
                    const fx = (p.x - c.x) / c.width
                    const beside = Panels.columns < Panels.maxColumns || Panels.aloneInColumn(panel)
                    edge = beside && fx < 0.25 ? "left" : beside && fx > 0.75 ? "right"
                         : (p.y - c.y) / c.height < 0.5 ? "top" : "bottom"
                    target = id
                    return
                }
                target = ""
            }
        }
    }

    component Frame: Item {
        id: frame
        property string panel
        property string title
        property string icon
        property bool refreshable: false
        // The panel's own header content (its tabs); else the icon and title.
        property Item headerItem: null
        onHeaderItemChanged: if (headerItem) { headerItem.parent = headSlot; headerItem.anchors.fill = headSlot }
        signal refreshRequested()
        default property alias content: body.data
        readonly property var cell: area.geometry.panels[panel]

        visible: cell !== undefined
        x: cell ? cell.x : 0
        y: cell ? cell.y : 0
        width: cell ? cell.width : 400
        height: cell ? cell.height : 400
        opacity: dragger.active ? 0.5 : 1

        Item {
            id: header
            width: parent.width
            height: Theme.sizeControlMd + Theme.spaceSm
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: frame.headerItem ? Theme.spaceXs + 2 : Theme.spaceMd
                anchors.rightMargin: Theme.spaceSm
                spacing: Theme.spaceXs
                // Icon and title: the drag handle (the buttons stay out of it).
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Item {
                        id: headSlot
                        anchors.fill: parent
                        // Tabs take the width they need; the rest of the row still drags.
                        z: 1
                    }
                    SxIcon { id: headIcon; visible: !frame.headerItem; anchors.verticalCenter: parent.verticalCenter; name: frame.icon; size: Theme.sizeIconSm; color: Theme.textMuted }
                    SxLabel {
                        visible: !frame.headerItem
                        anchors.left: headIcon.right
                        anchors.leftMargin: Theme.spaceXs + Theme.spaceXxs
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: frame.title
                        font.weight: Theme.fontWeightMedium
                    }
                    DragHandler {
                        id: dragger
                        target: null
                        enabled: Panels.panels.length > 1
                        onCentroidChanged: if (active) dropMark.follow(frame.panel, area.mapFromItem(null, centroid.scenePosition))
                        onActiveChanged: {
                            if (active) return
                            const to = dropMark.target
                            dropMark.target = ""
                            if (to.length > 0) Panels.move(frame.panel, to, dropMark.edge)
                        }
                        onCanceled: dropMark.target = ""
                    }
                }
                SxIconButton {
                    visible: frame.refreshable
                    iconName: "refresh"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Refresh")
                    onClicked: frame.refreshRequested()
                }
                SxIconButton {
                    iconName: "x"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Close %1").arg(frame.title.toLowerCase())
                    onClicked: Panels.close(frame.panel)
                }
            }
        }
        Item {
            id: body
            anchors.fill: parent
            anchors.topMargin: header.height
            clip: true
        }
    }
}
