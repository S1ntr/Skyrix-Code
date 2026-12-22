import QtQuick
import Skyrix

// Keeps the Ambient clock going while `active`.
QtObject {
    property bool active: false
    property bool counted: false
    function count(on) {
        if (on === counted) return
        counted = on
        Ambient.users += on ? 1 : -1
    }
    onActiveChanged: count(active)
    Component.onCompleted: count(active)
    Component.onDestruction: count(false)
}
