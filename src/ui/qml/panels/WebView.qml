import QtQuick
import QtWebEngine
import Skyrix

// The browser's page. Loaded only when the browser is first used (and only when
// Qt WebEngine is built in), so startup and headless runs stay light.
WebEngineView {
    id: view
    // The pane decides the size; a page must not widen the side panel.
    implicitWidth: 0
    implicitHeight: 0
    // Logins to the user's dev servers persist in Skyrix's own profile.
    profile: WebEngineProfile {
        storageName: "skyrix"
        offTheRecord: false
        httpCacheType: WebEngineProfile.DiskHttpCache
        // Downloads are not saved by the panel.
        onDownloadRequested: (download) => download.cancel()
    }
    settings.focusOnNavigationEnabled: false
    // New windows (target=_blank) open in the same view.
    onNewWindowRequested: (request) => view.url = request.requestedUrl
    // Camera, microphone, location, notifications: denied.
    onPermissionRequested: (permission) => permission.deny()
}
