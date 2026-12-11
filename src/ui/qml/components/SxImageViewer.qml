import QtQuick
import QtQuick.Templates as T
import Skyrix

// A picture over the whole window, fitted to it. Zoom with the wheel (around the pointer),
// the bar below or + / − / 0 / 1; a click toggles fitted / real size, drag looks around.
// Copy puts the picture on the clipboard. × in the corner, Esc or a click beside the
// picture closes it.
T.Popup {
    id: root
    property url source
    property string name: ""
    // Fitted to the window (follows its size), or a zoom of its own.
    property bool fitted: true
    property real zoom: 1
    readonly property real minZoom: Math.min(0.1, fitScale)
    readonly property real maxZoom: 8
    readonly property real zoomStep: 1.25

    readonly property real fitW: Math.max(1, width - 4 * Theme.spaceXl)
    readonly property real fitH: Math.max(1, view.height - 2 * Theme.spaceMd)
    readonly property real fitScale: img.implicitWidth > 0
        ? Math.min(1, fitW / img.implicitWidth, fitH / img.implicitHeight) : 1
    readonly property real shownScale: fitted ? fitScale : zoom
    readonly property bool ready: img.status === Image.Ready

    function show(url, title) {
        fitted = true
        zoom = 1
        source = url
        name = title || ""
        open()
    }
    // Zooms to `scale` keeping the point (px, py) of the view where it is (the view's middle
    // when not given).
    function zoomTo(scale, px, py) {
        if (!ready) return
        if (px === undefined) { px = view.width / 2; py = view.height / 2 }
        const rx = (view.contentX + px - frame.x) / frame.width
        const ry = (view.contentY + py - frame.y) / frame.height
        zoom = Math.max(minZoom, Math.min(maxZoom, scale))
        fitted = false
        view.contentX = Math.max(0, Math.min(view.contentWidth - view.width, rx * frame.width + frame.x - px))
        view.contentY = Math.max(0, Math.min(view.contentHeight - view.height, ry * frame.height + frame.y - py))
    }
    function zoomIn(px, py) { zoomTo(shownScale * zoomStep, px, py) }
    function zoomOut(px, py) { zoomTo(shownScale / zoomStep, px, py) }
    function fit() { fitted = true; view.contentX = 0; view.contentY = 0 }
    function copy() { if (ready) Attachments.copyImage(source) }

    parent: T.Overlay.overlay
    x: 0
    y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    modal: true
    focus: true
    closePolicy: T.Popup.CloseOnEscape
    onClosed: source = ""

    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    T.Overlay.modal: Item {}
    background: Rectangle {
        color: Theme.bgApp
        opacity: 0.97
    }

    contentItem: Item {
        focus: true
        Keys.onPressed: (event) => {
            const ctrl = event.modifiers & Qt.ControlModifier
            if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) root.zoomIn()
            else if (event.key === Qt.Key_Minus) root.zoomOut()
            else if (event.key === Qt.Key_0) root.fit()
            else if (event.key === Qt.Key_1) root.zoomTo(1)
            else if (ctrl && event.key === Qt.Key_C) root.copy()
            else return
            event.accepted = true
        }

        // A click beside the picture closes it.
        TapHandler { onTapped: if (!overPicture.hovered && !bar.hovered) root.close() }

        Flickable {
            id: view
            anchors.fill: parent
            anchors.topMargin: Math.max(Theme.sizeTitleBar, Theme.sizeControlMd) + Theme.spaceXl
            anchors.bottomMargin: bar.height + 2 * Theme.spaceLg
            contentWidth: Math.max(width, frame.width)
            contentHeight: Math.max(height, frame.height)
            interactive: frame.width > width || frame.height > height
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            // The wheel zooms around the pointer (a touchpad's two-finger scroll too).
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    const dy = event.angleDelta.y !== 0 ? event.angleDelta.y : event.pixelDelta.y
                    if (dy === 0) return
                    const p = view.mapFromItem(null, point.scenePosition.x, point.scenePosition.y)
                    root.zoomTo(root.shownScale * Math.pow(root.zoomStep, dy / 120), p.x, p.y)
                }
            }

            Item {
                id: frame
                width: Math.max(1, img.implicitWidth * root.shownScale)
                height: Math.max(1, img.implicitHeight * root.shownScale)
                x: Math.max(0, (view.width - width) / 2)
                y: Math.max(0, (view.height - height) / 2)
                Image {
                    id: img
                    anchors.fill: parent
                    source: root.source
                    asynchronous: true
                    smooth: root.shownScale < 2 // zoomed far in: real pixels, not a blur
                    mipmap: true
                    fillMode: Image.PreserveAspectFit
                }
                // Both taps take the click for themselves (WithinBounds): a passive one lets it
                // fall through the popup to the message below, whose own menu or picture would
                // open too. The view still pans: a drag goes to the Flickable.
                TapHandler {
                    enabled: root.ready
                    gesturePolicy: TapHandler.WithinBounds
                    onTapped: (point) => {
                        // Fitted → real size (more when it is small), around the clicked spot.
                        const p = frame.mapToItem(view, point.position.x, point.position.y)
                        if (root.fitted) root.zoomTo(Math.max(1, root.fitScale * 2), p.x, p.y)
                        else root.fit()
                    }
                }
                HoverHandler {
                    id: overPicture
                    cursorShape: view.interactive ? Qt.SizeAllCursor : Qt.PointingHandCursor
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    gesturePolicy: TapHandler.WithinBounds
                    onTapped: pictureMenu.popup()
                }
            }
        }

        SxMenu {
            id: pictureMenu
            SxMenuItem { text: qsTr("Copy image"); iconName: "copy"; shortcutText: "Ctrl+C"; onTriggered: root.copy() }
            SxMenuItem { text: qsTr("Fit to window"); iconName: "fit"; shortcutText: "0"; enabled: !root.fitted; onTriggered: root.fit() }
            SxMenuItem { text: qsTr("Actual size"); shortcutText: "1"; onTriggered: root.zoomTo(1) }
        }

        SxLabel {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spaceXl
            anchors.right: closeBtn.left
            anchors.rightMargin: Theme.spaceMd
            anchors.verticalCenter: closeBtn.verticalCenter
            text: root.name + (root.ready ? "  ·  " + img.implicitWidth + "×" + img.implicitHeight : "")
            secondary: true
            elide: Text.ElideMiddle
        }
        SxIconButton {
            id: closeBtn
            // In the title bar row, beside the window's own buttons (never under them).
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceSm + (WindowChrome.customFrame ? 3 * Theme.sizeCaptionButton + Theme.spaceSm : Theme.spaceSm)
            y: Math.max(Theme.spaceSm, (Theme.sizeTitleBar - height) / 2)
            iconName: "x"
            iconSize: Theme.sizeIconLg
            tooltip: qsTr("Close (Esc)")
            onClicked: root.close()
        }

        // Zoom and copy: a quiet bar under the picture.
        Rectangle {
            id: bar
            readonly property bool hovered: barHover.hovered
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.spaceLg
            width: barRow.implicitWidth + 2 * Theme.spaceXs
            height: barRow.implicitHeight + 2 * Theme.spaceXs
            radius: height / 2
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.border
            opacity: root.ready ? 1 : 0
            HoverHandler { id: barHover }

            Row {
                id: barRow
                anchors.centerIn: parent
                spacing: 2
                SxIconButton {
                    objectName: "imageViewer:zoomOut"
                    iconName: "zoom-out"
                    tooltip: qsTr("Zoom out (−)")
                    enabled: root.shownScale > root.minZoom + 0.001
                    onClicked: root.zoomOut()
                }
                // The zoom level; a click goes back to fitted.
                T.AbstractButton {
                    id: pct
                    anchors.verticalCenter: parent.verticalCenter
                    implicitWidth: Math.max(Theme.sizeControlMd * 1.6, pctText.implicitWidth + 2 * Theme.spaceSm)
                    implicitHeight: Theme.sizeControlMd
                    onClicked: root.fitted ? root.zoomTo(1) : root.fit()
                    background: Rectangle {
                        radius: Theme.radiusMd
                        color: pct.hovered ? Theme.bgHover : "transparent"
                    }
                    contentItem: SxLabel {
                        id: pctText
                        text: Math.round(root.shownScale * 100) + " %"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        font.features: { "tnum": 1 }
                        secondary: true
                    }
                    SxToolTip {
                        visible: pct.hovered
                        text: root.fitted ? qsTr("Actual size (1)") : qsTr("Fit to window (0)")
                    }
                }
                SxIconButton {
                    objectName: "imageViewer:zoomIn"
                    iconName: "zoom-in"
                    tooltip: qsTr("Zoom in (+)")
                    enabled: root.shownScale < root.maxZoom - 0.001
                    onClicked: root.zoomIn()
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: Theme.sizeControlMd * 0.55
                    color: Theme.border
                }
                SxIconButton {
                    iconName: "fit"
                    tooltip: qsTr("Fit to window (0)")
                    active: root.fitted
                    onClicked: root.fit()
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: Theme.sizeControlMd * 0.55
                    color: Theme.border
                }
                SxIconButton {
                    id: copyBtn
                    objectName: "imageViewer:copy"
                    property bool copied: false
                    iconName: copied ? "check" : "copy"
                    tooltip: copied ? qsTr("Copied") : qsTr("Copy image (Ctrl+C)")
                    onClicked: root.copy()
                    Timer { id: copiedTimer; interval: 1500; onTriggered: copyBtn.copied = false }
                }
            }
        }

        Connections {
            target: Attachments
            function onImageCopied(ok) {
                if (!root.opened) return
                copyBtn.copied = ok
                if (ok) copiedTimer.restart()
            }
        }
    }
}
