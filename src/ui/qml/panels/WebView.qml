import QtQuick
import QtWebEngine
import Skyrix
import "BrowserAgent.js" as Agent

// The browser's page. Loaded only when the browser is first used (and only when
// Qt WebEngine is built in), so startup and headless runs stay light.
WebEngineView {
    id: view
    // The pane decides the size; a page must not widen the side panel.
    implicitWidth: 0
    implicitHeight: 0
    // `profile`: its session's own (BrowserProfile.qml), given when the page is created.
    settings.focusOnNavigationEnabled: false
    // New windows (target=_blank) open in the same view.
    onNewWindowRequested: (request) => view.url = request.requestedUrl
    // Camera, microphone, location, notifications: denied.
    onPermissionRequested: (permission) => permission.deny()

    // fetch/XHR response bodies for browser_network {url}: recorded in the page's own world
    // from the moment each document is created.
    Component.onCompleted: {
        const script = WebEngine.script()
        script.name = "skyrix-recorder"
        script.sourceCode = Agent.recorder
        script.injectionPoint = WebEngineScript.DocumentCreation
        script.worldId = WebEngineScript.MainWorld
        script.runsOnSubFrames = false
        userScripts.insert(script)
    }

    // The page's console, latest last, for the agent's snapshot.
    property var consoleLines: []
    onJavaScriptConsoleMessage: (level, message, line, source) => {
        const kind = level === WebEngineView.ErrorMessageLevel ? "error"
                   : level === WebEngineView.WarningMessageLevel ? "warning" : "log"
        const where = source.length > 0 ? " (" + source.replace(/^.*\//, "") + ":" + line + ")" : ""
        const next = consoleLines.concat([kind + ": " + message.slice(0, 500) + where])
        consoleLines = next.slice(-50)
    }
    onUrlChanged: consoleLines = []

    // A page finished loading, or failed (browser_open waits for it).
    signal loadFinished(bool ok, string error)
    // Why the shown page failed ("" = it did not): the panel shows its own error page with
    // a retry instead of Chromium's. A load the user stopped or replaced is no failure.
    property string loadError: ""
    property string failedUrl: ""
    onLoadingChanged: (info) => {
        if (info.status === WebEngineView.LoadStartedStatus) {
            picking = false // a new page drops the picker
            loadError = ""
        } else if (info.status === WebEngineView.LoadSucceededStatus) {
            loadError = ""
            loadFinished(true, "")
        } else if (info.status === WebEngineView.LoadFailedStatus) {
            if (info.errorCode !== -3) { // net::ERR_ABORTED
                failedUrl = info.url.toString()
                loadError = info.errorString || qsTr("The page could not be loaded.")
            }
            loadFinished(false, info.errorString)
        }
    }
    function retry() {
        const u = failedUrl.length > 0 ? failedUrl : url.toString()
        loadError = ""
        if (url.toString() === u) reload(); else url = u
    }
    // Ctrl+Shift+R: the page and everything it loads again, past the cache.
    function hardReload() { triggerWebAction(WebEngineView.ReloadAndBypassCache) }
    // Zoom in steps the way browsers do; 100 % again with resetZoom().
    readonly property var zoomSteps: [0.5, 0.67, 0.75, 0.8, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2]
    function zoomBy(dir) {
        const z = zoomFactor
        let i = zoomSteps.findIndex(s => s >= z - 0.001)
        if (i < 0) i = zoomSteps.length - 1
        if (dir > 0 && zoomSteps[i] <= z + 0.001) i = Math.min(zoomSteps.length - 1, i + 1)
        if (dir < 0) i = Math.max(0, i - 1)
        zoomFactor = zoomSteps[i]
    }
    function resetZoom() { zoomFactor = 1 }

    // --- Element picker: the user points at an element, it goes to the chat ----------
    property bool picking: false
    signal picked(string text)
    function startPicking() {
        runJavaScript(Agent.pickStart, WebEngineScript.ApplicationWorld, (ok) => { picking = ok === true })
    }
    function stopPicking() {
        picking = false
        runJavaScript(Agent.pickStop, WebEngineScript.ApplicationWorld)
    }
    Timer {
        interval: 120
        repeat: true
        running: view.picking
        onTriggered: view.runJavaScript(Agent.pickPoll, WebEngineScript.ApplicationWorld, (p) => {
            if (!p) return
            view.picking = false
            if (!p.cancelled) view.picked(Agent.pickedText(p))
        })
    }

    // --- The agent's actions (BrowserPanel calls them; `done(ok, text)`) -------------
    function agentSnapshot(done) {
        runJavaScript(Agent.snapshot, WebEngineScript.ApplicationWorld, (r) => {
            if (!r) { done(false, "The page could not be read (it may still be loading)."); return }
            // Errors first, then the latest of the rest: what the agent most needs.
            const errors = consoleLines.filter(l => l.startsWith("error"))
            const rest = consoleLines.filter(l => !l.startsWith("error"))
            done(true, Agent.describe(r, errors.slice(-10).concat(rest.slice(-10))))
        })
    }
    function agentClick(ref, done) {
        runJavaScript(Agent.click(ref), WebEngineScript.ApplicationWorld, (r) => {
            if (!r || r.error) done(false, Agent.refError(r ? r.error : "", ref))
            else done(true, "Clicked element " + ref + ".")
        })
    }
    function agentType(ref, text, submit, done) {
        runJavaScript(Agent.type(ref, text, submit), WebEngineScript.ApplicationWorld, (r) => {
            if (!r || r.error) done(false, Agent.refError(r ? r.error : "", ref))
            else done(true, "Typed into element " + ref + (submit ? " and pressed Enter." : "."))
        })
    }
    // Real keys and pointer moves (trusted, as the user's own).
    PageInput { id: pageInput }
    function agentScreenshot(done) {
        view.grabToImage(result => {
            Sessions.browser.replyImage(done.id, result.image,
                "Screenshot of “" + (view.title || view.url) + "” (" + Math.round(view.width) + "×" + Math.round(view.height) + ").")
        })
    }
    function agentScroll(ref, pixels, to, done) {
        runJavaScript(Agent.scroll(ref, pixels, to), WebEngineScript.ApplicationWorld, (r) => {
            if (!r || r.error) done(false, Agent.refError(r ? r.error : "", ref))
            else done(true, r.at)
        })
    }
    function agentPress(keys, done) {
        if (pageInput.press(view, keys)) done(true, "Pressed " + keys + ".")
        else done(false, "\"" + keys + "\" is not a key: use names like Enter, Tab, Escape, ArrowDown, Ctrl+A.")
    }
    function agentHover(ref, done) {
        runJavaScript(Agent.centre(ref), WebEngineScript.ApplicationWorld, (r) => {
            if (!r || r.error) { done(false, Agent.refError(r ? r.error : "", ref)); return }
            const z = view.zoomFactor || 1
            pageInput.hover(view, r.x * z, r.y * z)
            done(true, "The pointer is over element " + ref + ".")
        })
    }
    function agentSelect(ref, option, done) {
        runJavaScript(Agent.select(ref, option), WebEngineScript.ApplicationWorld, (r) => {
            if (r && r.ok) done(true, "Chose “" + r.chosen + "” in element " + ref + ".")
            else if (r && r.error === "notselect") done(false, "Element " + ref + " is not a <select>: click it and pick the option instead.")
            else if (r && r.error === "nooption") done(false, "No option “" + option + "”. It has: " + r.options.join(", "))
            else done(false, Agent.refError(r ? r.error : "", ref))
        })
    }
    // Polls the page until the text is there (or gone), at most `seconds`.
    function agentWait(text, gone, seconds, done) {
        const until = Date.now() + seconds * 1000
        const check = () => runJavaScript(Agent.hasText(text), WebEngineScript.ApplicationWorld, (has) => {
            if ((has === true) !== gone) { done(true, gone ? "“" + text + "” is gone." : "“" + text + "” is on the page."); return }
            if (Date.now() >= until) { done(false, (gone ? "“" + text + "” is still on the page" : "“" + text + "” did not appear") + " after " + seconds + " s."); return }
            waitTimer.next = check
            waitTimer.restart()
        })
        check()
    }
    Timer { id: waitTimer; interval: 250; property var next: null; onTriggered: if (next) next() }
    function agentNavigate(action, done) {
        if (action === "back" && !view.canGoBack) { done(false, "There is no page to go back to."); return }
        if (action === "forward" && !view.canGoForward) { done(false, "There is no page to go forward to."); return }
        if (action === "back") view.goBack()
        else if (action === "forward") view.goForward()
        else view.reload()
        done(true, action === "reload" ? "Reloading the page." : "Went " + action + ". Take a browser_snapshot once it has loaded.")
    }
    function agentConsole(errorsOnly, done) {
        const lines = errorsOnly ? consoleLines.filter(l => l.startsWith("error")) : consoleLines
        done(true, lines.length === 0 ? (errorsOnly ? "No errors in the console." : "The console is empty.")
                                      : lines.join("\n"))
    }
    function agentNetwork(done) {
        runJavaScript(Agent.network, WebEngineScript.MainWorld, (r) => {
            if (r === undefined || r === null) { done(false, "The page could not be read (it may still be loading)."); return }
            done(true, String(r))
        })
    }
    function agentResponses(filter, done) {
        runJavaScript(Agent.responses(filter), WebEngineScript.MainWorld, (r) => {
            if (r === undefined || r === null) { done(false, "The page could not be read (it may still be loading)."); return }
            done(true, String(r))
        })
    }
    function agentStorage(area, key, done) {
        runJavaScript(Agent.storageRead(area, key), WebEngineScript.MainWorld, (r) => {
            if (r === undefined || r === null) { done(false, "The page could not be read (it may still be loading)."); return }
            done(true, String(r))
        })
    }
    function agentStorageSet(area, op, key, value, done) {
        runJavaScript(Agent.storageWrite(area, op, key, value), WebEngineScript.MainWorld, (r) => {
            if (r !== "ok") { done(false, r ? String(r) : "The page could not be changed (it may still be loading)."); return }
            const where = area === "cookies" ? "cookie" : area + "Storage"
            done(true, op === "clear" ? "Cleared " + (area === "cookies" ? "the cookies scripts can see" : where) + "."
                     : op === "remove" ? "Removed " + where + " “" + key + "”."
                     : "Set " + where + " “" + key + "”. Reload the page if the app reads it only on start.")
        })
    }
    function agentEval(script, done) {
        runJavaScript(Agent.evaluate(script), WebEngineScript.MainWorld, (r) => {
            const s = r === undefined || r === null ? "null" : String(r)
            done(!s.startsWith("Error: "), s)
        })
    }
}
