import QtQuick
import QtQuick.Templates as T
import Skyrix

// A picture over the whole window: fitted to it, a click shows it at its real size
// (drag or scroll to look around), another click fits it again. × in the corner,
// Esc or a click beside the picture closes it.
T.Popup {
    id: root
    property url source
    property string name: ""
    // The picture is larger than the window: a click toggles fitted / real size.
    readonly property bool canZoom: img.implicitWidth > fitW || img.implicitHeight > fitH
    property bool actualSize: false

    readonly property real fitW: Math.max(1, width - 4 * Theme.spaceXl)
    readonly property real fitH: Math.max(1, height - Math.max(Theme.sizeTitleBar, Theme.sizeControlMd) - Theme.sizeControlMd - 2 * Theme.spaceXl)
    readonly property real fitScale: img.implicitWidth > 0
        ? Math.min(1, fitW / img.implicitWidth, fitH / img.implicitHeight) : 1
    readonly property real shownScale: actualSize ? 1 : fitScale

    function show(url, title) {
        actualSize = false
        source = url
        name = title || ""
        open()
    }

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
        // A click beside the picture closes it.
        TapHandler { onTapped: if (!overPicture.hovered) root.close() }

        Flickable {
            id: view
            anchors.fill: parent
            anchors.topMargin: Math.max(Theme.sizeTitleBar, Theme.sizeControlMd) + Theme.spaceXl
            anchors.bottomMargin: Theme.sizeControlMd + Theme.spaceXl
            contentWidth: Math.max(width, frame.width)
            contentHeight: Math.max(height, frame.height)
            interactive: root.actualSize
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            Item {
                id: frame
                width: img.implicitWidth * root.shownScale
                height: img.implicitHeight * root.shownScale
                x: Math.max(0, (view.width - width) / 2)
                y: Math.max(0, (view.height - height) / 2)
                Image {
                    id: img
                    anchors.fill: parent
                    source: root.source
                    asynchronous: true
                    smooth: true
                    mipmap: true
                    fillMode: Image.PreserveAspectFit
                }
                TapHandler {
                    enabled: root.canZoom
                    onTapped: (point) => {
                        // Keep the clicked spot under the mouse when zooming in.
                        const fx = point.position.x / frame.width, fy = point.position.y / frame.height
                        root.actualSize = !root.actualSize
                        if (root.actualSize) {
                            view.contentX = Math.max(0, Math.min(view.contentWidth - view.width, fx * img.implicitWidth - view.width / 2))
                            view.contentY = Math.max(0, Math.min(view.contentHeight - view.height, fy * img.implicitHeight - view.height / 2))
                        }
                    }
                }
                HoverHandler { id: overPicture; cursorShape: !root.canZoom ? Qt.ArrowCursor : root.actualSize ? Qt.SizeAllCursor : Qt.PointingHandCursor }
            }
        }

        SxLabel {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spaceXl
            anchors.right: closeBtn.left
            anchors.rightMargin: Theme.spaceMd
            anchors.verticalCenter: closeBtn.verticalCenter
            text: root.name + (img.status === Image.Ready
                    ? "  ·  " + img.implicitWidth + "×" + img.implicitHeight
                      + (root.shownScale < 1 ? "  ·  " + Math.round(root.shownScale * 100) + " %" : "")
                    : "")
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
        SxLabel {
            visible: root.canZoom
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.spaceMd + (Theme.sizeControlMd - height) / 2
            text: root.actualSize ? qsTr("Click to fit the window") : qsTr("Click to see it at full size")
            muted: true
            font.pixelSize: Theme.fontSizeSm
        }
    }
}
