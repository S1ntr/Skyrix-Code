import QtQuick
import Skyrix

// The wheel inside a block that scrolls on its own within a scrolling view (a thought, a
// command's output, code, a diff in the conversation): put one in that Flickable.
//
// One gesture scrolls one thing, as in a browser. A gesture that starts over the block
// scrolls only the block, also once it reaches its top or end (the view around it stays
// still); a gesture that starts over the view goes on scrolling the view when a block
// slides under the pointer. A short pause ends the gesture. A block whose content fits
// leaves the wheel to the view.
//
// The view around it takes part when it has `sxWheelRoot: true`, `wheelOwner` and `latchWheel(owner)`
// (the latch) and `wheelScroll(dx, dy, precise)`; see Transcript. Without one, the block just scrolls.
WheelHandler {
    id: root
    // Set it: a handler declared in a Flickable lives on its content item.
    property Flickable flickable: null
    readonly property bool canScrollY: flickable && flickable.contentHeight > flickable.height + 1
    readonly property bool canScrollX: flickable && flickable.contentWidth > flickable.width + 1

    target: null
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    acceptedModifiers: Qt.KeyboardModifierMask
    enabled: canScrollY || canScrollX
    // The user moved the block (not the view around it).
    signal scrolled()

    // The view this block sits in (the nearest one that latches the wheel), or null.
    function outerView() {
        for (let p = flickable ? flickable.parent : null; p; p = p.parent)
            if (p.sxWheelRoot === true) return p
        return null
    }

    // Scrolls the block by a step of the wheel (dx/dy in pixels); true when it took it.
    function scrollBy(dx, dy, precise) {
        if (!flickable) return false
        let took = false
        if (dy !== 0 && canScrollY) {
            const maxY = flickable.originY + flickable.contentHeight - flickable.height
            const from = glideY.running ? glideY.to : flickable.contentY
            const to = Math.max(flickable.originY, Math.min(maxY, from + dy))
            glideY.stop()
            if (precise) flickable.contentY = to
            else { glideY.from = flickable.contentY; glideY.to = to; glideY.start() }
            took = true
        }
        if (dx !== 0 && canScrollX) {
            const maxX = flickable.originX + flickable.contentWidth - flickable.width
            flickable.contentX = Math.max(flickable.originX, Math.min(maxX, flickable.contentX + dx))
            took = true
        }
        if (took) scrolled()
        return took
    }

    // Wheel deltas as pixels: a touchpad's exactly, a notch of a wheel as a few lines.
    function deltas(event) {
        const precise = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
        const notch = Qt.styleHints.wheelScrollLines * Theme.fontSizeLg * 2 / 120
        let dx = precise ? -event.pixelDelta.x : -event.angleDelta.x * notch
        let dy = precise ? -event.pixelDelta.y : -event.angleDelta.y * notch
        if (dx === 0 && canScrollX && (event.modifiers & Qt.ShiftModifier)) {
            dx = dy // Shift + wheel: sideways
            dy = 0
        }
        return { dx: dx, dy: dy, precise: precise }
    }

    onWheel: (event) => {
        const d = deltas(event)
        if (d.dx === 0 && d.dy === 0) return
        const view = outerView()
        // This gesture already belongs to the view (or another block): it goes on there.
        if (view && view.wheelOwner && view.wheelOwner !== root) {
            view.wheelScroll(d.dx, d.dy, d.precise)
            return
        }
        // A new gesture: the block takes it when it can move that way; otherwise the view.
        const vertical = Math.abs(d.dy) >= Math.abs(d.dx)
        if (view && !view.wheelOwner && (vertical ? !canScrollY : !canScrollX)) {
            view.wheelScroll(d.dx, d.dy, d.precise)
            return
        }
        if (view) view.latchWheel(root)
        scrollBy(d.dx, d.dy, d.precise)
    }

    // (A handler takes no children: held in a property.)
    readonly property NumberAnimation glide: NumberAnimation {
        id: glideY
        target: root.flickable
        property: "contentY"
        duration: Theme.motionFast
        easing.type: Easing.OutCubic
    }
}
