import QtQuick
import QtQuick.Window
import QtWebEngine
import Skyrix

// Chromium's developer tools for one page of the browser panel, in a window of their own
// (the side panel is too narrow to share). Made on demand: WebEngine loads only with it.
Window {
    id: win
    // The page under inspection (a WebView); null closes the window's link to it.
    property var inspected: null
    width: 960
    height: 640
    color: Theme.bgApp
    title: qsTr("Developer tools") + (inspected && inspected.title ? " – " + inspected.title : "")

    WebEngineView {
        id: tools
        anchors.fill: parent
        inspectedView: win.inspected
        onWindowCloseRequested: win.close()
    }
    onClosing: inspected = null
}
