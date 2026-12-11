import QtQuick
import Skyrix

// A project's mark: a solid folder in the project's colour (picked by the user, otherwise chosen
// from the folder name so it never changes). In dark themes the colour is lifted a little so the
// deep palette keeps its contrast against dark surfaces.
Item {
    id: root
    // The project's folder name (the key of its colour).
    property string project
    property int size: Theme.sizeIconLg + 2
    // Kept for callers that preview a name not saved yet; the mark itself shows no text.
    property string label: Workspace.projectLabel(project)
    // Overridable for a preview of a colour not saved yet.
    property color tint: Workspace.projectTint(project)
    implicitWidth: size
    implicitHeight: size
    width: size
    height: size
    Accessible.ignored: true

    SxIcon {
        anchors.fill: parent
        size: root.size
        name: "folder-fill"
        color: Theme.isDark ? Qt.tint(root.tint, Qt.rgba(1, 1, 1, 0.18)) : root.tint
    }
}
