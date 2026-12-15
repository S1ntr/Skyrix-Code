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
            documents += 1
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
    // The page's process died (out of memory, a crash in the page): the page loads again by
    // itself. One that keeps dying stays down, with the error page's retry.
    property var crashes: []
    onRenderProcessTerminated: (status, code) => {
        if (status === WebEngineView.NormalTerminationStatus) return
        const now = Date.now()
        crashes = crashes.filter(t => now - t < 60000).concat([now])
        if (crashes.length <= 2) { Qt.callLater(view.reload); return }
        failedUrl = url.toString()
        loadError = qsTr("The page crashed.")
        loadFinished(false, loadError)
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
    // A click takes the element; right after, the page's visible part is grabbed and the
    // element outlined on it (Attachments.addPickedElement). `picked(pick, ticket)`: the
    // element's details ({selector, text, html, url, rect, viewport}) and the Attachments
    // ticket of the picture, -1 when none could be taken (the page changed meanwhile, or
    // it is not on screen).
    property bool picking: false
    property bool capturing: false
    signal picked(var pick, int ticket)
    function startPicking() {
        if (capturing) return // the last element is still being captured
        const c = Theme.accent
        const colour = "rgb(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + ")"
        runJavaScript(Agent.pickStart(colour), WebEngineScript.ApplicationWorld, (ok) => { picking = ok === true })
    }
    // An element clicked just before (not yet taken by the poll) is still captured.
    function stopPicking() {
        picking = false
        runJavaScript(Agent.pickStop, WebEngineScript.ApplicationWorld, (p) => {
            if (p && !p.cancelled && p.selector !== undefined) capture(p)
        })
    }
    // Off screen (another tab) or out of reach (another session shown): picking ends; a
    // picture already being taken still goes to the session it was picked in.
    onVisibleChanged: if (!visible && picking) stopPicking()
    onEnabledChanged: if (!enabled && picking) stopPicking()
    // Counts the documents: a picture taken after the next one started is not this page's.
    property int documents: 0
    Timer {
        interval: 120
        repeat: true
        running: view.picking
        // Whichever of the poll and stopPicking() reaches the page first takes the element
        // (the page runs them in order), so it is captured exactly once.
        onTriggered: view.runJavaScript(Agent.pickPoll, WebEngineScript.ApplicationWorld, (p) => {
            if (!p) return
            view.picking = false
            if (!p.cancelled) view.capture(p)
        })
    }
    function capture(p) {
        const documentAt = documents
        const urlAt = url.toString()
        const samePage = () => documentAt === documents && urlAt === url.toString()
        let done = false
        const finish = (ticket) => {
            if (done) return
            done = true
            captureLimit.stop()
            capturing = false
            picked(p, ticket)
        }
        capturing = true
        captureLimit.finish = finish
        captureLimit.restart()
        // The project whose new session a draft browser's element goes to: the one open now.
        p.project = Sessions.currentProjectId
        let r = p.rect, vp = p.viewport
        const shoot = () => {
            if (done) return
            if (!r || !vp || !visible || width < 1 || height < 1) { finish(-1); return }
            // The picture goes to C++ straight from the grab: passed on through another
            // JavaScript function first, it arrives empty.
            const started = grabToImage(result => {
                if (done) return
                finish(samePage() ? Attachments.addPickedElement(result.image, Qt.rect(r.x, r.y, r.w, r.h),
                                                                  Qt.size(vp.w, vp.h), Theme.accent,
                                                                  Agent.pickedName(p))
                                  : -1)
            })
            if (!started) finish(-1)
        }
        // Measured once more right before the picture (a scroll may still have been going).
        const grab = () => {
            if (done) return
            runJavaScript(Agent.pickMeasure, WebEngineScript.ApplicationWorld, (m) => {
                if (m && m.rect && m.viewport) { r = m.rect; vp = m.viewport }
                shoot()
            })
        }
        // The picker's outline left the page at the click: a frame or two later it is off
        // the screen too.
        const wait = Math.max(0, 60 - (p.age || 0))
        if (wait > 0) { captureDelay.next = grab; captureDelay.interval = wait; captureDelay.restart() }
        else grab()
    }
    Timer { id: captureDelay; property var next: null; onTriggered: if (next) next() }
    // A grab that never answers (the window went away): the details still go to the chat.
    Timer {
        id: captureLimit
        interval: 3000
        property var finish: null
        onTriggered: if (finish) finish(-1)
    }

    // --- The agent's actions (BrowserSession calls them; `done(ok, text)`) ------------
    // An action that changes the page (click, type, press, choose, hover) answers with what
    // it changed once the page has settled, so the agent needs no new snapshot or screenshot
    // to see the effect. Clicks and keys are real input (trusted, as the user's own); an
    // element real input cannot reach (covered) is clicked by events instead.

    // Runs `fn` after `ms` (several may wait at once: parallel tool calls).
    property var laterQueue: []
    function later(fn, ms) {
        laterQueue = laterQueue.concat([{ at: Date.now() + ms, fn: fn }])
        laterTimer.start()
    }
    Timer {
        id: laterTimer
        interval: 40
        repeat: true
        onTriggered: {
            const now = Date.now()
            const due = view.laterQueue.filter(x => x.at <= now)
            view.laterQueue = view.laterQueue.filter(x => x.at > now)
            if (view.laterQueue.length === 0) stop()
            for (const d of due) d.fn()
        }
    }
    readonly property int isolated: WebEngineScript.ApplicationWorld

    // The snapshot as text (`done(ok, text)`).
    function agentSnapshot(done) {
        runJavaScript(Agent.snapshot, isolated, (r) => {
            if (!r) { done(false, "The page could not be read (it may still be loading)."); return }
            // Errors first, then the latest of the rest: what the agent most needs.
            const errors = consoleLines.filter(l => l.startsWith("error"))
            const rest = consoleLines.filter(l => !l.startsWith("error"))
            done(true, Agent.describe(r, errors.slice(-10).concat(rest.slice(-10))))
        })
    }
    // Waits until the page has settled after an action (a page that started loading has
    // loaded; the content has stopped changing for a moment, at most a few seconds), then
    // answers `lead` with what changed. A new document is described whole.
    function settle(lead, done) {
        const started = Date.now()
        const report = () => runJavaScript(Agent.changes, isolated, (c) => {
            if (!c) { done(true, lead + "\n\nThe page could not be read afterwards (it may still be loading)."); return }
            if (c.fresh) {
                agentSnapshot((ok, text) => done(true, lead + "\n\nA new page loaded.\n" + text))
                return
            }
            done(true, lead + "\n\n" + Agent.describeChanges(c))
        })
        const step = () => {
            const waited = Date.now() - started
            if (view.loading && waited < 15000) { later(step, 150); return }
            runJavaScript(Agent.quiet, isolated, (q) => {
                if (typeof q === "number" && q < 300 && Date.now() - started < 3000) { later(step, 100); return }
                report()
            })
        }
        later(step, 250)
    }
    // Why the element of an action could not be found.
    function aimError(r, args) {
        const e = r ? r.error : ""
        if (e === "notext") return "No element with the text “" + args.text + "” is on the page. Take a browser_snapshot to see what is there."
        if (e === "nopoint") return "Nothing is at " + Math.round(args.x) + ", " + Math.round(args.y) + " (outside the page?)."
        if (!r) return "The page could not be read (it may still be loading)."
        return Agent.refError(e, args.ref)
    }
    // Finds the element of an action (`ref`, `text`, or `x`, `y` in pixels of the view, as in
    // a screenshot) and scrolls it into view: `then(r)` with r.x, r.y in pixels of the view.
    function aim(args, then, done) {
        const z = view.zoomFactor || 1
        const a = { ref: Number(args.ref || 0), text: args.target || "" }
        const xy = a.ref <= 0 && a.text.length === 0 && args.x !== undefined && args.y !== undefined
        if (xy) { a.x = Number(args.x) / z; a.y = Number(args.y) / z }
        runJavaScript(Agent.aim(a, xy), isolated, (r) => {
            if (!r || r.error) { done(false, aimError(r, { ref: a.ref, text: a.text, x: args.x, y: args.y })); return }
            r.x = xy ? Number(args.x) : r.x * z
            r.y = xy ? Number(args.y) : r.y * z
            r.name = "element " + r.ref + " (" + r.label + ")"
            then(r)
        })
    }
    function agentClick(args, done) {
        aim(args, (r) => {
            let lead = "Clicked " + r.name + (r.how ? ", " + r.how : "") + "."
            if (r.free && pageInput.click(view, r.x, r.y)) { settle(lead, done); return }
            runJavaScript(Agent.fireAimed, isolated, (ok) => {
                if (ok !== true) { done(false, "Element " + r.ref + " left the page before it could be clicked."); return }
                if (r.covered.length > 0)
                    lead += " Something covers it (" + r.covered + "), so the click went to the element directly." +
                            " If a dialog or banner is in the way, close it first."
                settle(lead, done)
            })
        }, done)
    }
    function agentHover(args, done) {
        aim(args, (r) => {
            if (!pageInput.hover(view, r.x, r.y)) { done(false, "The page cannot take input yet: wait until it has loaded."); return }
            settle("The pointer is over " + r.name + ".", done)
        }, done)
    }
    // Types into element `ref`, or into the focused element without one.
    function agentType(args, done) {
        const text = String(args.text === undefined ? "" : args.text)
        const typeNow = (name) => runJavaScript(Agent.typeAimed(text, args.append === true), isolated, (r) => {
            if (!r || r.error === "stale") { done(false, args.ref > 0 ? Agent.refError("stale", args.ref) : "No field has the focus: give the field's ref."); return }
            if (r.error === "notfield") { done(false, (name || "The focused element") + " is not a text field (" + r.label + "). Give the ref of an input, a textarea or an editable element."); return }
            let lead = (args.append === true ? "Added “" : "Typed “") + text + "” into " + (name || "the focused field") + "."
            if (r.value !== text && args.append !== true) lead += " It now holds “" + r.value + "”."
            if (args.submit === true) {
                lead += " Pressed Enter."
                if (pageInput.press(view, "Enter") === 1) { settle(lead, done); return }
                runJavaScript(Agent.submitAimed, isolated, () => settle(lead, done))
                return
            }
            settle(lead, done)
        })
        if (Number(args.ref || 0) > 0) aim({ ref: args.ref }, (r) => typeNow(r.name), done)
        else runJavaScript(Agent.mark, isolated, () => typeNow(""))
    }
    // Real keys while the page is on screen; events made in the page otherwise.
    function agentPress(keys, done) {
        const notAKey = "\"" + keys + "\" is not a key: use names like Enter, Tab, Escape, ArrowDown, Ctrl+A, or one character."
        runJavaScript(Agent.mark, isolated, () => {
            const sent = pageInput.press(view, keys)
            if (sent === 1) { settle("Pressed " + keys + ".", done); return }
            if (sent === -1) { done(false, notAKey); return }
            runJavaScript(Agent.pressKeys(keys), WebEngineScript.MainWorld, (r) => {
                if (r === "notakey") done(false, notAKey)
                else if (r !== "ok") done(false, "The page could not take the key (it may still be loading).")
                else settle("Pressed " + keys + ".", done)
            })
        })
    }
    // Real keys and pointer moves (trusted, as the user's own).
    PageInput { id: pageInput }
    // The picture is the view's size: x, y in it are what browser_click takes.
    function agentScreenshot(done) {
        const w = Math.max(1, Math.round(view.width)), h = Math.max(1, Math.round(view.height))
        const started = view.grabToImage(result => {
            Sessions.browser.replyImage(done.id, result.image,
                "Screenshot of “" + (view.title || view.url) + "” (" + w + "×" + h + " px). To click something " +
                "you see, prefer its ref from browser_snapshot; browser_click also takes x and y in pixels of this picture.")
        }, Qt.size(w, h))
        if (!started) done(false, "The page could not be captured (it is not on screen).")
    }
    function agentScroll(ref, pixels, to, done) {
        runJavaScript(Agent.scroll(ref, pixels, to), isolated, (r) => {
            if (!r || r.error) done(false, Agent.refError(r ? r.error : "", ref))
            else done(true, r.at)
        })
    }
    function agentSelect(ref, option, done) {
        runJavaScript(Agent.select(ref, option), isolated, (r) => {
            if (r && r.ok) settle("Chose “" + r.chosen + "” in element " + ref + ".", done)
            else if (r && r.error === "notselect") done(false, "Element " + ref + " is not a <select>: click it, then click the option.")
            else if (r && r.error === "nooption") done(false, "No option “" + option + "”. It has: " + r.options.join(", "))
            else done(false, Agent.refError(r ? r.error : "", ref))
        })
    }
    // Polls the page until the text is there (or gone), at most `seconds`; without a text,
    // just waits that long.
    function agentWait(text, gone, seconds, done) {
        if (String(text || "").length === 0) {
            later(() => done(true, "Waited " + seconds + " s."), seconds * 1000)
            return
        }
        const until = Date.now() + seconds * 1000
        const check = () => runJavaScript(Agent.hasText(text), isolated, (has) => {
            if ((has === true) !== gone) { done(true, gone ? "“" + text + "” is gone." : "“" + text + "” is on the page."); return }
            if (Date.now() >= until) { done(false, (gone ? "“" + text + "” is still on the page" : "“" + text + "” did not appear") + " after " + seconds + " s."); return }
            later(check, 250)
        })
        check()
    }
    // Back, forward, reload: answered with the page once it has loaded.
    function agentNavigate(action, done) {
        if (action === "back" && !view.canGoBack) { done(false, "There is no page to go back to."); return }
        if (action === "forward" && !view.canGoForward) { done(false, "There is no page to go forward to."); return }
        if (action === "back") view.goBack()
        else if (action === "forward") view.goForward()
        else view.reload()
        const started = Date.now()
        const lead = action === "reload" ? "Reloaded the page." : "Went " + action + "."
        const step = () => {
            if (view.loading && Date.now() - started < 15000) { later(step, 150); return }
            agentSnapshot((ok, text) => done(true, lead + "\n\n" + text))
        }
        later(step, 300)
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
    // A Promise (or a script with await) is waited for, at most 30 s.
    function agentEval(script, done) {
        const finish = (r) => {
            const s = r === undefined || r === null ? "null" : String(r)
            done(!s.startsWith("Error: "), s)
        }
        runJavaScript(Agent.evaluate(script), WebEngineScript.MainWorld, (r) => {
            const s = r === undefined || r === null ? "" : String(r)
            if (!s.startsWith("\u0001pending:")) { finish(r); return }
            const id = s.slice(9)
            const until = Date.now() + 30000
            const poll = () => runJavaScript(Agent.evalResult(id), WebEngineScript.MainWorld, (v) => {
                if (v !== null && v !== undefined) { finish(v); return }
                if (Date.now() >= until) { done(false, "The Promise did not settle within 30 s."); return }
                later(poll, 100)
            })
            later(poll, 50)
        })
    }
}
