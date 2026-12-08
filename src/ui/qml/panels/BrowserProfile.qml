import QtQuick
import QtWebEngine

// A session's browser profile: without a storage name it is off the record, so cookies,
// logins, storage and cache live in memory only and belong to this one session. A new
// session starts with a clean browser; nothing is left on disk.
WebEngineProfile {
    httpCacheType: WebEngineProfile.MemoryHttpCache
    // Downloads are not saved by the panel.
    onDownloadRequested: (download) => download.cancel()
}
