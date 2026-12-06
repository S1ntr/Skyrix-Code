import QtQuick
import Skyrix

// A project's mark: a folder, since a project is a folder on disk. It takes the
// project's own colour (Workspace.projectLooks); without one it stays neutral.
SxIcon {
    id: root
    // The project's folder name (the key of its colour).
    property string project
    property bool active: false
    property bool open: false

    readonly property string tint: project.length > 0 ? Workspace.projectColor(project) : ""
    name: open ? "folder-open" : "folder"
    size: Theme.sizeIconMd
    color: tint.length > 0 ? tint : active ? Theme.textPrimary : Theme.textSecondary
}
