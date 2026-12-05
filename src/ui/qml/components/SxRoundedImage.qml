import QtQuick
import Skyrix

// A picture with rounded corners and a hairline, on a known background. The corners
// are painted over in `background` (no layers or effects: those render transparent on
// some GPUs). Loads off the UI thread.
Item {
    id: root
    property url source
    property int radius: Theme.radiusLg
    property color background: Theme.bgSurface
    property int fillMode: Image.PreserveAspectCrop
    readonly property int status: image.status
    readonly property size sourceSize: Qt.size(image.implicitWidth, image.implicitHeight)

    Rectangle {
        anchors.fill: parent
        color: Theme.bgActive // until it has loaded
        visible: image.status !== Image.Ready
    }
    Image {
        id: image
        anchors.fill: parent
        source: root.source
        sourceSize.width: Math.ceil(root.width * 2)
        sourceSize.height: Math.ceil(root.height * 2)
        fillMode: root.fillMode
        asynchronous: true
        smooth: true
        mipmap: true
    }
    Canvas {
        id: corners
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            const w = width, h = height, r = Math.min(root.radius, w / 2, h / 2)
            ctx.reset()
            ctx.fillStyle = root.background
            ctx.fillRule = Qt.OddEvenFill
            ctx.beginPath()
            ctx.rect(0, 0, w, h)
            ctx.roundedRect(0, 0, w, h, r, r)
            ctx.fill()
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        Connections {
            target: root
            function onBackgroundChanged() { corners.requestPaint() }
            function onRadiusChanged() { corners.requestPaint() }
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: "transparent"
        border.width: 1
        border.color: Theme.border
    }
}
