import QtQuick
import QtWebEngine

// A session's browser profile: its own cookies, logins and site storage, so sessions never
// see each other's. keepIn(): kept in the session's folder (Sessions.browser.profileFor),
// session cookies included, so after a restart or a crash the sites are still signed in.
// Without a folder it is off the record, in memory only.
WebEngineProfile {
    id: profile
    function keepIn(name, path) {
        storageName = name // first: a profile without a name cannot leave memory
        persistentStoragePath = path
        offTheRecord = false
        cookies.keep(profile, path)
    }
    readonly property BrowserCookies cookies: BrowserCookies {}
    persistentCookiesPolicy: offTheRecord ? WebEngineProfile.NoPersistentCookies
                                          : WebEngineProfile.ForcePersistentCookies
    httpCacheType: WebEngineProfile.MemoryHttpCache
    // Downloads are not saved by the panel.
    onDownloadRequested: (download) => download.cancel()
}
