import QtQuick
import Skyrix

// An empty stretch of the title bar: drag moves the window (the system's own move, so
// snap and drag-out-of-maximized work), a double click maximizes or restores it.
// Put it under the bar's controls: they take their own presses first.
MouseArea {
    id: root
    visible: WindowChrome.customFrame
    acceptedButtons: Qt.LeftButton
    property point pressPos
    property double lastClick: 0
    onPressed: (mouse) => {
        pressPos = Qt.point(mouse.x, mouse.y)
        // Counted here: the double-click event does not always reach a frameless window.
        const now = Date.now()
        if (now - lastClick < Application.styleHints.mouseDoubleClickInterval) {
            lastClick = 0
            WindowChrome.toggleMaximized(root.Window.window)
        } else {
            lastClick = now
        }
    }
    onPositionChanged: (mouse) => {
        if (!pressed || !root.Window.window) return
        if (Math.abs(mouse.x - pressPos.x) + Math.abs(mouse.y - pressPos.y) < Application.styleHints.startDragDistance) return
        lastClick = 0
        root.Window.window.startSystemMove()
    }
}
