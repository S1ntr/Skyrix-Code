import QtQuick
import Skyrix

// A project's mark: a rounded tile with the initials of its name on the project's colour
// (picked by the user, otherwise chosen from the folder name so it never changes).
Rectangle {
    id: root
    // The project's folder name (the key of its colour and name).
    property string project
    property int size: Theme.sizeIconLg + 2
    // Overridable for a preview of a name or colour not saved yet.
    property string label: Workspace.projectLabel(project)
    property string tint: Workspace.projectTint(project)
    implicitWidth: size
    implicitHeight: size
    width: size
    height: size
    radius: Math.round(size * 0.28)
    color: tint
    Accessible.ignored: true

    Text {
        anchors.centerIn: parent
        text: Workspace.projectInitials(root.label)
        color: Workspace.inkOn(root.tint)
        font.family: Theme.fontUiResolved
        font.pixelSize: Math.max(8, Math.round(root.size * (text.length > 1 ? 0.48 : 0.56)))
        font.weight: Theme.fontWeightSemibold
        font.letterSpacing: text.length > 1 ? -0.2 : 0
    }
}
