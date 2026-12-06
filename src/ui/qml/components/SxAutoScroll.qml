import QtQuick
import Skyrix

// Autoscroll with the mouse wheel button, as in a browser: hold the wheel down and move the
// pointer away from where it was pressed to scroll that way, faster the further it goes.
// A short click instead keeps it going with the pointer until the next click, Esc or the wheel.
// SxScrollBar adds one to every Flickable it is attached to; elsewhere hold it in a property
// (not as a child, which would scroll with the content) with `parent` and `flickable` set.
MouseArea {
    id: root
    property Flickable flickable: null
    readonly property bool active: d.mode !== ""
    signal started()
    signal finished()

    function stop() {
        if (d.mode === "") return
        d.mode = ""
        root.finished()
    }

    anchors.fill: parent
    z: 1000
    visible: flickable !== null
    acceptedButtons: active ? Qt.AllButtons : Qt.MiddleButton
    // Only while it follows the pointer without a button held; otherwise hover stays with the content.
    hoverEnabled: d.mode === "sticky"
    preventStealing: true
    // Reset (not an arrow) when idle, so the content's own cursors show through.
    cursorShape: active ? Qt.SizeVerCursor : undefined

    QtObject {
        id: d
        property string mode: "" // "" | "drag" (wheel held) | "sticky" (after a click)
        property point origin
        property point pos
        property bool moved: false
        property double pressedAt: 0
        readonly property real dead: 10 // px around the origin that do not scroll
        readonly property real offset: pos.y - origin.y
        readonly property int dir: Math.abs(offset) <= dead ? 0 : offset < 0 ? -1 : 1
    }

    onPressed: (mouse) => {
        if (d.mode === "sticky") { root.stop(); return } // this click only ends it
        const f = root.flickable
        if (mouse.button !== Qt.MiddleButton || !f || f.contentHeight <= f.height + 1) {
            mouse.accepted = false
            return
        }
        d.origin = Qt.point(mouse.x, mouse.y)
        d.pos = d.origin
        d.moved = false
        d.pressedAt = Date.now()
        d.mode = "drag"
        root.started()
    }
    onPositionChanged: (mouse) => {
        if (!root.active) return
        d.pos = Qt.point(mouse.x, mouse.y)
        if (Math.abs(d.offset) > d.dead) d.moved = true
    }
    onReleased: {
        if (d.mode !== "drag") return
        if (!d.moved && Date.now() - d.pressedAt < 400) d.mode = "sticky"
        else root.stop()
    }
    onCanceled: root.stop()
    onWheel: (wheel) => {
        root.stop()
        wheel.accepted = false // the content still scrolls
    }
    onVisibleChanged: if (!visible) stop()

    Shortcut {
        sequence: "Esc"
        enabled: root.active
        onActivated: root.stop()
    }

    FrameAnimation {
        running: root.active
        onTriggered: {
            const f = root.flickable
            if (!f || d.dir === 0) return
            const ex = Math.abs(d.offset) - d.dead
            // px per second: gentle near the origin, quick further out.
            const speed = Math.min(9000, ex * 6 + ex * ex * 0.04)
            const top = f.originY - f.topMargin
            const bottom = Math.max(top, f.originY + f.contentHeight + f.bottomMargin - f.height)
            f.contentY = Math.max(top, Math.min(bottom, f.contentY + d.dir * speed * frameTime))
        }
    }

    // The anchor: where it was pressed, with the direction it scrolls lit.
    Rectangle {
        visible: root.active
        x: Math.round(d.origin.x - width / 2)
        y: Math.round(d.origin.y - height / 2)
        width: Theme.sizeControlMd
        height: width
        radius: width / 2
        color: Theme.bgElevated
        border.width: 1
        border.color: Theme.borderStrong
        SxIcon {
            anchors.horizontalCenter: parent.horizontalCenter
            y: Theme.spaceXxs
            name: "chevron-up"
            size: Theme.sizeIconSm - 2
            color: d.dir < 0 ? Theme.textPrimary : Theme.textMuted
        }
        Rectangle {
            anchors.centerIn: parent
            width: 3
            height: 3
            radius: 1.5
            color: Theme.textSecondary
        }
        SxIcon {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.spaceXxs
            name: "chevron-down"
            size: Theme.sizeIconSm - 2
            color: d.dir > 0 ? Theme.textPrimary : Theme.textMuted
        }
    }
}
