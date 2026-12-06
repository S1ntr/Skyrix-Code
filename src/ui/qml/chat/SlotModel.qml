import QtQuick
import Skyrix

// A model of `size` empty rows for a Repeater whose delegates read their data by index.
// Changing `size` only adds or removes the difference, so existing delegates (and their
// selection, hover and cursor) survive while a streamed message grows. A plain array
// model would destroy and recreate every delegate on each change.
ListModel {
    id: root
    property int size: 0

    function sync() {
        while (root.count < root.size)
            root.append({ slot: root.count })
        if (root.count > root.size)
            root.remove(root.size, root.count - root.size)
    }

    onSizeChanged: sync()
    Component.onCompleted: sync()
}
