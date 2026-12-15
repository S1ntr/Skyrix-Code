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
    // Folds an open panel into its icon (as its own minimize button does).
    signal minimizeRequested(string panel)
    color: Theme.bgApp
    // Minimized panels that unfold from their icon when they open again.
    property var unfold: []
    Connections {
        target: Panels
        function onChanged() {
            const add = Panels.minimized.filter((p) => root.unfold.indexOf(p) < 0)
            if (add.length > 0) root.unfold = root.unfold.concat(add)
        }
    }

    // Divider from the chat: starts below the top bar (the bar's own line runs under the icons).
    Rectangle { y: Theme.sizeTitleBar; width: 1; height: parent.height - Theme.sizeTitleBar; color: Theme.border }

    // Own title bar (Windows): empty parts of the top bar move the window.
    SxWindowDragArea { width: parent.width; height: Theme.sizeTitleBar }

    // Top bar: the panel controls sit at the window's right edge (PanelCluster), left of
    // the window buttons on Windows.
    PanelCluster {
        id: cluster
        anchors.right: parent.right
        anchors.rightMargin: Theme.spaceSm + (WindowChrome.customFrame ? 3 * Theme.sizeCaptionButton : 0)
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

        // Browser and terminal live in loaders: closing for good drops their state.
        Frame {
            id: browserFrame
            panel: "browser"; title: qsTr("Browser"); icon: "globe"
            headerItem: browserLoader.item ? browserLoader.item.header : null
            Loader { id: browserLoader; anchors.fill: parent; active: browserFrame.alive; sourceComponent: BrowserPanel {} }
            // The agent reached for the browser after the user closed it: it comes back
            // minimized (the top bar shows the agent at work; a click shows it).
            Connections {
                target: Sessions.browser
                function onOpenRequested() {
                    browserFrame.alive = true
                    if (!Panels.isOpen("browser") && Panels.minimized.indexOf("browser") < 0) {
                        Panels.open("browser")
                        Panels.minimize("browser")
                    }
                }
            }
            // Dev (--open panel:browser:reopen): closed for good, then an agent request.
            Connections {
                target: Workspace
                function onDevOpen(what) {
                    if (what !== "browser:reopen") return
                    browserFrame.closeForGood()
                    Qt.callLater(() => Sessions.browser.devRequest(Sessions.currentSessionId, "open", { url: "data:text/html,<title>Reopened</title><p>ok</p>" }))
                }
            }
        }
        Frame {
            id: terminalFrame
            panel: "terminal"; title: qsTr("Terminal"); icon: "terminal"
            headerItem: terminalLoader.item ? terminalLoader.item.header : null
            Loader {
                id: terminalLoader
                anchors.fill: parent
                active: terminalFrame.alive
                sourceComponent: TerminalPanel { active: terminalFrame.visible }
            }
        }
        // Files, and an open file in the editor to the left of the tree: one panel. The
        // tree keeps its width, the editor takes the rest; the line between them moves.
        Frame {
            id: filesFrame
            panel: "files"; title: qsTr("Files"); icon: "folder"
            actionsItem: filesPanel.actions
            headerItem: filesHead
            // Too narrow for both (e.g. the drawer): the editor takes the panel, "+" shows the
            // tree in its place until a file is picked.
            readonly property bool roomy: width >= Theme.sizeEditorMin + Theme.sizeFilesTreeMin + 1
            property bool browsing: false
            readonly property bool editing: Editor.documents.length > 0 && !(browsing && !roomy)
            readonly property bool both: editing && roomy
            property real treeWidth: Number(LayoutState.value("filesTree", Theme.sizeFilesTreeDefault))
            readonly property real treeShown: !editing ? width : !roomy ? 0
                : Math.round(Math.max(Theme.sizeFilesTreeMin, Math.min(treeWidth, width - Theme.sizeEditorMin - 1)))
            divider: both ? width - treeShown - 1 : -1
            Connections {
                target: Workspace
                function onPanelRequested(panel) { if (panel === "editor") filesFrame.browsing = false }
            }
            Connections {
                target: editorPanel
                function onTabPicked() { filesFrame.browsing = false }
            }
            onDividerMoved: (x) => {
                treeWidth = Math.max(Theme.sizeFilesTreeMin, Math.min(width - x - 1, width - Theme.sizeEditorMin - 1))
                LayoutState.setValue("filesTree", treeWidth)
            }

            EditorPanel {
                id: editorPanel
                visible: filesFrame.editing
                width: filesFrame.both ? filesFrame.divider : parent.width
                height: parent.height
                onOpenFileRequested: {
                    if (filesFrame.roomy) filesPanel.focusFilter()
                    else { filesFrame.browsing = true; Qt.callLater(filesPanel.focusFilter) }
                }
            }
            FilesPanel {
                id: filesPanel
                visible: filesFrame.treeShown > 0
                x: filesFrame.both ? filesFrame.divider + 1 : 0
                width: filesFrame.treeShown
                height: parent.height
                active: filesFrame.visible
            }
            // Header: the editor's tabs above the editor, "Files" above the tree.
            Item {
                id: filesHead
                // The tree's left edge in this item (the header row starts `lead` into the frame).
                readonly property real treeX: (filesFrame.both ? filesFrame.divider + 1 : filesFrame.editing ? filesFrame.width : 0) - filesFrame.lead
                Item {
                    id: tabsBox
                    // Narrow: the tabs take the whole header (also while picking a file, to go back).
                    visible: filesFrame.both || (!filesFrame.roomy && Editor.documents.length > 0)
                    width: filesFrame.roomy ? Math.max(0, filesHead.treeX - Theme.spaceSm) : filesHead.width
                    height: parent.height
                    clip: true
                    Component.onCompleted: {
                        editorPanel.header.parent = tabsBox
                        editorPanel.header.anchors.fill = tabsBox
                    }
                }
                SxIcon {
                    id: filesIcon
                    visible: !tabsBox.visible || filesFrame.roomy
                    x: filesHead.treeX + Theme.spaceMd
                    anchors.verticalCenter: parent.verticalCenter
                    name: "folder"; size: Theme.sizeIconSm; color: Theme.textMuted
                }
                SxLabel {
                    visible: filesIcon.visible
                    anchors.left: filesIcon.right
                    anchors.leftMargin: Theme.spaceXs + Theme.spaceXxs
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Files")
                    font.weight: Theme.fontWeightMedium
                }
            }
        }
        Frame {
            panel: "session"; title: qsTr("Info"); icon: "info"
            InfoPanel { anchors.fill: parent }
        }
        Frame {
            panel: "sidechat"; title: qsTr("Side chat"); icon: "message"
            actionsItem: sideChat.actions
            SideChatPanel { id: sideChat; anchors.fill: parent }
            Connections {
                target: Sessions
                // /sidechat: the model picked in the panel applies before the question goes.
                function onSideRequested() {
                    if (sideChat.chosenModel.length > 0) Sessions.setSideModel(sideChat.chosenModel)
                    Qt.callLater(sideChat.focusInput)
                }
            }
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
        Connections {
            target: root
            function onMinimizeRequested(panel) { if (panel === frame.panel && frame.visible) frame.minimize() }
        }
        property string panel
        property string title
        property string icon
        // The panel's own buttons, before the close button.
        property Item actionsItem: null
        onActionsItemChanged: if (actionsItem) actionsItem.parent = actionsSlot
        // The panel's own header content (its tabs); else the icon and title.
        property Item headerItem: null
        onHeaderItemChanged: if (headerItem) { headerItem.parent = headSlot; headerItem.anchors.fill = headSlot }
        default property alias content: body.data
        readonly property var cell: area.geometry.panels[panel]
        // Where the header row starts (its content's left edge in the frame).
        readonly property real lead: headerItem ? Theme.spaceXs + 2 : Theme.spaceMd
        // A line splitting the panel top to bottom, header included, at this x (-1: none);
        // dragging it reports the new x.
        property real divider: -1
        signal dividerMoved(real x)
        // False after a hard close: content with state (loaders) is destroyed until reopened.
        property bool alive: true
        function closeForGood() {
            alive = false
            root.unfold = root.unfold.filter((p) => p !== panel)
            if (panel === "files") // open files without unsaved changes go with it
                for (let i = Editor.documents.length - 1; i >= 0; --i)
                    if (!Editor.documents[i].dirty) Editor.close(i)
            if (panel === "browser") // this session's tabs go; its logins stay
                Sessions.browser.saveTabs(Sessions.currentSessionId, {})
            Panels.close(panel)
        }

        visible: cell !== undefined
        x: cell ? cell.x : 0
        y: cell ? cell.y : 0
        width: cell ? cell.width : 400
        height: cell ? cell.height : 400
        opacity: (dragger.active ? 0.5 : 1) * fade

        // Minimize folds the panel into its icon in the top bar (its content lives on);
        // opening unfolds it from there, back in its place.
        property real fade: 1
        transform: Scale { id: fold }
        function aimAtIcon() {
            const p = cluster.iconCenter(panel, frame)
            fold.origin.x = p.x
            fold.origin.y = p.y
        }
        function minimize() {
            if (foldIn.running) return
            aimAtIcon()
            z = 5
            foldIn.start()
        }
        ParallelAnimation {
            id: foldIn
            NumberAnimation { target: fold; properties: "xScale,yScale"; to: 0.05; duration: Theme.motionNormal; easing.type: Easing.InCubic }
            NumberAnimation { target: frame; property: "fade"; to: 0; duration: Theme.motionNormal; easing.type: Easing.InCubic }
            onFinished: {
                Panels.minimize(frame.panel)
                frame.z = 0
                fold.xScale = 1
                fold.yScale = 1
                frame.fade = 1
            }
        }
        ParallelAnimation {
            id: foldOut
            NumberAnimation { target: fold; properties: "xScale,yScale"; from: 0.05; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { target: frame; property: "fade"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
        onVisibleChanged: if (visible) alive = true
        Connections {
            target: frame
            function onVisibleChanged() { if (frame.visible && root.unfold.indexOf(frame.panel) >= 0) frame.unfoldNow() }
        }
        function unfoldNow() {
            root.unfold = root.unfold.filter((p) => p !== panel)
            Qt.callLater(() => { frame.aimAtIcon(); foldOut.start() })
        }

        Item {
            id: header
            width: parent.width
            height: Theme.sizeControlMd + Theme.spaceSm
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: frame.lead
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
                Item {
                    id: actionsSlot
                    implicitWidth: childrenRect.width
                    implicitHeight: childrenRect.height
                }
                SxIconButton {
                    iconName: "minus"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Minimize %1 (keeps it as it is)").arg(frame.title.toLowerCase())
                    onClicked: frame.minimize()
                }
                SxIconButton {
                    iconName: "x"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Close %1").arg(frame.title.toLowerCase())
                    onClicked: frame.closeForGood()
                }
            }
        }
        Item {
            id: body
            anchors.fill: parent
            anchors.topMargin: header.height
            clip: true
        }
        Rectangle {
            visible: frame.divider >= 0
            x: frame.divider
            width: 1
            height: parent.height
            color: split.pressed ? Theme.focusRing : split.containsMouse ? Theme.borderStrong : Theme.border
            MouseArea {
                id: split
                anchors.centerIn: parent
                width: 7
                height: parent.height
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SplitHCursor
                onPositionChanged: (mouse) => { if (pressed) frame.dividerMoved(mapToItem(frame, mouse.x, 0).x) }
            }
        }
    }
}
