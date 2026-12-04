import QtQuick
import QtQuick.Dialogs
import Skyrix

// Native folder picker for adding a project. Created on demand (Loader in Main)
// so headless runs never instantiate a platform dialog.
FolderDialog {
    title: qsTr("Add project folder")
    onAccepted: Sessions.addProject(selectedFolder.toString())
}
