.pragma library

// Scripts the agent's browser tools run in a page (WebView.qml). snapshot, click and type
// run in an isolated world: they see the page's DOM but not its JavaScript, and the page
// cannot see them. Element refs live in that world (window.__skyrixRefs), never in the DOM.

// Numbers the interactive elements that are visible, reads the page text.
var snapshot = "(function () {\n" +
"  const refs = [];\n" +
"  const lines = [];\n" +
"  const sel = 'a[href],button,input:not([type=hidden]),select,textarea,summary,' +\n" +
"              '[role=button],[role=link],[role=checkbox],[role=tab],[role=menuitem],' +\n" +
"              '[contenteditable=\"\"],[contenteditable=true],[onclick],[tabindex]:not([tabindex=\"-1\"])';\n" +
"  const visible = el => {\n" +
"    const r = el.getBoundingClientRect();\n" +
"    if (r.width < 1 || r.height < 1) return false;\n" +
"    const s = getComputedStyle(el);\n" +
"    return s.visibility !== 'hidden' && s.display !== 'none' && s.opacity !== '0';\n" +
"  };\n" +
"  const clip = (t, n) => { t = (t || '').replace(/\\s+/g, ' ').trim(); return t.length > n ? t.slice(0, n) + '…' : t; };\n" +
"  const roleOf = el => {\n" +
"    const r = el.getAttribute('role'); if (r) return r;\n" +
"    const t = el.tagName.toLowerCase();\n" +
"    if (t === 'a') return 'link';\n" +
"    if (t === 'input') { const ty = (el.type || 'text').toLowerCase();\n" +
"      return ty === 'checkbox' || ty === 'radio' ? ty : ty === 'submit' || ty === 'button' ? 'button' : 'textbox'; }\n" +
"    if (t === 'textarea') return 'textbox';\n" +
"    if (t === 'select') return 'combobox';\n" +
"    return t === 'button' || t === 'summary' ? 'button' : t;\n" +
"  };\n" +
"  const nameOf = el => clip(el.getAttribute('aria-label') || el.labels?.[0]?.innerText ||\n" +
"                     el.placeholder || el.title || el.alt || el.innerText || el.value || '', 80);\n" +
"  for (const el of document.querySelectorAll(sel)) {\n" +
"    if (!visible(el) || refs.length >= 300) continue;\n" +
"    refs.push(el);\n" +
"    let line = '[ref=' + refs.length + '] ' + roleOf(el) + ' \"' + nameOf(el) + '\"';\n" +
"    if ('value' in el && el.tagName !== 'BUTTON' && roleOf(el) === 'textbox') line += ' value=\"' + clip(el.value, 60) + '\"';\n" +
"    if (el.type === 'checkbox' || el.type === 'radio') line += el.checked ? ' checked' : '';\n" +
"    if (el.disabled) line += ' disabled';\n" +
"    if (el.tagName === 'A') line += ' -> ' + clip(el.getAttribute('href'), 80);\n" +
"    lines.push(line);\n" +
"  }\n" +
"  window.__skyrixRefs = refs;\n" +
"  const captcha = [...document.querySelectorAll('iframe[src],div[class],div[id]')].some(e =>\n" +
"    /recaptcha|hcaptcha|turnstile|challenges\\.cloudflare|arkoselabs|funcaptcha|captcha/i.test((e.src || '') + ' ' + (e.className || '') + ' ' + (e.id || '')));\n" +
"  return { title: document.title, url: location.href, elements: lines.join('\\n'), captcha: captcha,\n" +
"           text: clip(document.body ? document.body.innerText : '', 6000) };\n" +
"})()";

// Looks up element `ref` of the latest snapshot, or returns why it cannot.
function findRef(ref) {
    return "  const refs = window.__skyrixRefs;\n" +
        "  if (!refs) return { error: 'nosnapshot' };\n" +
        "  const el = refs[" + (ref - 1) + "];\n" +
        "  if (!el) return { error: 'unknown' };\n" +
        "  if (!el.isConnected) return { error: 'stale' };\n"
}

// Why an action on element `ref` failed, for the model.
function refError(error, ref) {
    if (error === "nosnapshot") return "Take a browser_snapshot first: it numbers the elements."
    if (error === "unknown") return "There is no element " + ref + " in the latest snapshot."
    return "Element " + ref + " is not on the page any more: take a new browser_snapshot."
}

function click(ref) {
    return "(function () {\n" + findRef(ref) +
        "  el.scrollIntoView({ block: 'center', inline: 'center' });\n" +
        "  if (el.focus) el.focus();\n" +
        "  el.click();\n" +
        "  return { ok: true };\n" +
        "})()"
}

function type(ref, text, submit) {
    return "(function () {\n" + findRef(ref) +
        "  el.scrollIntoView({ block: 'center' });\n" +
        "  el.focus();\n" +
        "  const text = " + JSON.stringify(text) + ";\n" +
        "  if (el.isContentEditable) { el.textContent = text; }\n" +
        "  else {\n" +
        "    // The prototype's setter: frameworks that track `value` (React) see the change.\n" +
        "    const proto = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement.prototype\n" +
        "                : el.tagName === 'SELECT' ? HTMLSelectElement.prototype : HTMLInputElement.prototype;\n" +
        "    const set = Object.getOwnPropertyDescriptor(proto, 'value');\n" +
        "    if (set && set.set) set.set.call(el, text); else el.value = text;\n" +
        "  }\n" +
        "  el.dispatchEvent(new Event('input', { bubbles: true }));\n" +
        "  el.dispatchEvent(new Event('change', { bubbles: true }));\n" +
        (submit ?
        "  const opts = { key: 'Enter', code: 'Enter', keyCode: 13, which: 13, bubbles: true };\n" +
        "  el.dispatchEvent(new KeyboardEvent('keydown', opts));\n" +
        "  el.dispatchEvent(new KeyboardEvent('keyup', opts));\n" +
        "  if (el.form) { if (el.form.requestSubmit) el.form.requestSubmit(); else el.form.submit(); }\n" : "") +
        "  return { ok: true };\n" +
        "})()"
}

// Runs in the page's own world, so the agent can read the app's state. The value of the
// last expression comes back as JSON.
function evaluate(script) {
    return "(function () {\n" +
        "  try {\n" +
        "    const v = (0, eval)(" + JSON.stringify(script) + ");\n" +
        "    if (v && typeof v.then === 'function') return JSON.stringify('(a Promise: await is not supported; read the value it sets instead)');\n" +
        "    const seen = new WeakSet();\n" +
        "    const out = JSON.stringify(v === undefined ? null : v, (k, x) => {\n" +
        "      if (x instanceof Node) return '<' + x.nodeName.toLowerCase() + '>';\n" +
        "      if (typeof x === 'object' && x !== null) { if (seen.has(x)) return '[circular]'; seen.add(x); }\n" +
        "      return typeof x === 'function' ? '[function]' : x;\n" +
        "    });\n" +
        "    return out.length > 20000 ? out.slice(0, 20000) + '…' : out;\n" +
        "  } catch (e) { return 'Error: ' + e; }\n" +
        "})()"
}

// --- Element picker (the user points at an element to send it to the chat) ----------
// Starts picking: an outline follows the pointer (and the page when it scrolls); a click
// takes the element; Esc cancels. A transparent sheet over the page takes the pointer, so
// the page never sees the click, a press or a hover of its own: links do not open,
// buttons do not fire, nothing gets focus. The wheel still scrolls the page. The result
// waits in window.__skyrixPick; the element in window.__skyrixPickEl.
// `outline`: the colour of the outline (the theme's accent).
function pickStart(outline) {
    return "(function () {\n" +
"  if (window.__skyrixPickStop) window.__skyrixPickStop();\n" +
"  window.__skyrixPick = null;\n" +
"  window.__skyrixPickEl = null;\n" +
"  window.__skyrixPickLast = null;\n" +
"  const colour = " + JSON.stringify(String(outline || "#3B8BFF")) + ";\n" +
"  const sheet = document.createElement('div');\n" +
"  sheet.style.cssText = 'position:fixed;inset:0;z-index:2147483647;cursor:crosshair;background:transparent';\n" +
"  const box = document.createElement('div');\n" +
"  box.style.cssText = 'position:fixed;pointer-events:none;z-index:2147483647;box-sizing:border-box;' +\n" +
"    'border:1.5px solid ' + colour + ';border-radius:3px;display:none';\n" +
"  const tint = document.createElement('div');\n" +
"  tint.style.cssText = 'position:absolute;inset:0;background:' + colour + ';opacity:0.08';\n" +
"  box.append(tint);\n" +
"  const tag = document.createElement('div');\n" +
"  tag.style.cssText = 'position:fixed;pointer-events:none;z-index:2147483647;font:500 11px/1.6 system-ui,sans-serif;' +\n" +
"    'color:#fff;background:' + colour + ';padding:0 6px;border-radius:3px;display:none;white-space:nowrap';\n" +
"  document.documentElement.append(sheet, box, tag);\n" +
"  const ours = new Set([sheet, box, tint, tag]);\n" +
"  const css = s => window.CSS && CSS.escape ? CSS.escape(s) : s;\n" +
"  const selectorOf = el => {\n" +
"    const parts = [];\n" +
"    for (let e = el; e && e.nodeType === 1 && parts.length < 5; e = e.parentElement) {\n" +
"      if (e.id) { parts.unshift('#' + css(e.id)); break; }\n" +
"      let p = e.tagName.toLowerCase();\n" +
"      const cls = [...e.classList].filter(c => !/^(css|sc|jsx|svelte)-/.test(c)).slice(0, 2);\n" +
"      if (cls.length) p += '.' + cls.map(css).join('.');\n" +
"      const sib = e.parentElement ? [...e.parentElement.children].filter(x => x.tagName === e.tagName) : [];\n" +
"      if (sib.length > 1) p += ':nth-of-type(' + (sib.indexOf(e) + 1) + ')';\n" +
"      parts.unshift(p);\n" +
"    }\n" +
"    return parts.join(' > ');\n" +
"  };\n" +
"  const under = (x, y) => document.elementsFromPoint(x, y).find(e => !ours.has(e)) || null;\n" +
"  let current = null, lastX = -1, lastY = -1;\n" +
"  const show = () => {\n" +
"    if (!current || !current.isConnected) { box.style.display = 'none'; tag.style.display = 'none'; return; }\n" +
"    const r = current.getBoundingClientRect();\n" +
"    Object.assign(box.style, { display: 'block', left: r.left + 'px', top: r.top + 'px', width: r.width + 'px', height: r.height + 'px' });\n" +
"    tag.textContent = selectorOf(current).split(' > ').pop() + '  ' + Math.round(r.width) + '×' + Math.round(r.height);\n" +
"    Object.assign(tag.style, { display: 'block', left: Math.max(0, r.left) + 'px', top: (r.top >= 19 ? r.top - 19 : Math.max(0, r.bottom)) + 'px' });\n" +
"  };\n" +
"  const point = (x, y) => { lastX = x; lastY = y; const el = under(x, y); if (el !== current) { current = el; show(); } };\n" +
"  const move = ev => { ev.stopPropagation(); point(ev.clientX, ev.clientY); };\n" +
"  // Scrolled under a still pointer: what is under it now, and where it is.\n" +
"  const scrolled = () => { if (lastX >= 0) { current = under(lastX, lastY); } show(); };\n" +
"  const swallow = ev => { ev.preventDefault(); ev.stopPropagation(); ev.stopImmediatePropagation(); };\n" +
"  const take = ev => {\n" +
"    swallow(ev);\n" +
"    if (ev.button !== undefined && ev.button !== 0) return;\n" +
"    const el = under(ev.clientX, ev.clientY) || current;\n" +
"    if (!el) return;\n" +
"    const text = (el.innerText || el.value || el.getAttribute('aria-label') || el.alt || '').replace(/\\s+/g, ' ').trim();\n" +
"    const html = el.outerHTML.replace(/\\s+/g, ' ');\n" +
"    const r = el.getBoundingClientRect();\n" +
"    window.__skyrixPickEl = el;\n" +
"    window.__skyrixPick = { selector: selectorOf(el), text: text.slice(0, 160), html: html.slice(0, 400),\n" +
"                            url: location.href, at: performance.now(),\n" +
"                            rect: { x: r.left, y: r.top, w: r.width, h: r.height } };\n" +
"    stop();\n" +
"  };\n" +
"  const key = ev => { if (ev.key === 'Escape') { swallow(ev); window.__skyrixPick = { cancelled: true }; stop(); } };\n" +
"  const blocked = ['mousedown', 'mouseup', 'pointerdown', 'pointerup', 'dblclick', 'auxclick', 'contextmenu',\n" +
"                   'touchstart', 'touchend', 'mouseover', 'mouseout', 'pointerover', 'pointerout'];\n" +
"  const stop = () => {\n" +
"    sheet.removeEventListener('mousemove', move, true);\n" +
"    sheet.removeEventListener('click', take, true);\n" +
"    for (const t of blocked) sheet.removeEventListener(t, swallow, true);\n" +
"    removeEventListener('keydown', key, true);\n" +
"    removeEventListener('scroll', scrolled, true);\n" +
"    removeEventListener('resize', scrolled, true);\n" +
"    sheet.remove(); box.remove(); tag.remove();\n" +
"    window.__skyrixPickStop = null;\n" +
"  };\n" +
"  sheet.addEventListener('mousemove', move, true);\n" +
"  sheet.addEventListener('click', take, true);\n" +
"  for (const t of blocked) sheet.addEventListener(t, swallow, true);\n" +
"  addEventListener('keydown', key, true);\n" +
"  addEventListener('scroll', scrolled, true);\n" +
"  addEventListener('resize', scrolled, true);\n" +
"  window.__skyrixPickStop = stop;\n" +
"  return true;\n" +
"})()"
}

// Takes the picked element (once), or null while the user is still pointing. Measured
// again here, together with the window's size, so the outline drawn on the picture taken
// right after sits where the element is now. `age`: ms since the click (the picture waits
// until the picker's own outline has gone from the screen).
var pickTake = "  const p = window.__skyrixPick;\n" +
"  window.__skyrixPick = null;\n" +
"  const el = window.__skyrixPickEl;\n" +
"  window.__skyrixPickEl = null;\n" +
"  if (!p || p.cancelled) return p;\n" +
"  window.__skyrixPickLast = el;\n" +
"  if (el && el.isConnected) { const r = el.getBoundingClientRect(); p.rect = { x: r.left, y: r.top, w: r.width, h: r.height }; }\n" +
"  p.viewport = { w: innerWidth, h: innerHeight };\n" +
"  p.age = performance.now() - p.at;\n" +
"  return p;\n"
var pickPoll = "(function () {\n" + pickTake + "})()"
// Where the taken element is right now (and the window's size), measured again just before
// the picture is taken: the page may still have been scrolling. null when it is gone.
var pickMeasure = "(function () {\n" +
"  const el = window.__skyrixPickLast;\n" +
"  window.__skyrixPickLast = null;\n" +
"  if (!el || !el.isConnected) return null;\n" +
"  const r = el.getBoundingClientRect();\n" +
"  return { rect: { x: r.left, y: r.top, w: r.width, h: r.height }, viewport: { w: innerWidth, h: innerHeight } };\n" +
"})()"

// Ends picking; an element already clicked (not yet taken) comes back, so it is not lost
// when picking ends right after the click (another session, another tab).
var pickStop = "(function () {\n  if (window.__skyrixPickStop) window.__skyrixPickStop();\n" + pickTake + "})()"

// The picked element as a message part the user can edit before sending. `withShot`: a
// picture of the page with the element outlined goes with it.
function pickedText(p, withShot) {
    const where = /^(data|about|blob):/.test(p.url) ? "on the page" : "in " + p.url
    let out = "Element " + where + ": `" + p.selector + "`"
    if (p.text.length > 0) out += " (“" + p.text + "”)"
    if (withShot) out += "\nThe attached screenshot shows the visible part of the page; the element is outlined."
    out += "\n```html\n" + p.html + "\n```\n"
    return out
}

// The picture's file name: the element's last selector part, e.g. "Element button.save.png".
function pickedName(p) {
    const last = String(p.selector || "").split(" > ").pop()
        .replace(/:[a-z-]+(\([^)]*\))?/g, "").replace(/[\\/:*?"<>|]+/g, "").slice(0, 40)
    return "Element" + (last.length > 0 ? " " + last : "") + ".png"
}

// The snapshot as the model reads it.
function describe(r, consoleLines) {
    let out = "Page: " + (r.title || "(no title)") + "\nURL: " + r.url + "\n\n"
    out += r.elements.length > 0 ? "Interactive elements:\n" + r.elements + "\n\n"
                                 : "No interactive elements.\n\n"
    out += "Text:\n" + (r.text.length > 0 ? r.text : "(empty)")
    if (consoleLines.length > 0)
        out += "\n\nConsole (latest):\n" + consoleLines.join("\n")
    if (r.captcha)
        out += "\n\nA CAPTCHA is on this page. Do not try to solve or get around it: ask the user to " +
               "solve it in the browser panel (with ask_user where you have it), then take a new snapshot."
    return out
}

// Where element `ref` is (its centre, in the page's viewport), scrolled into view first.
function centre(ref) {
    return "(function () {\n" + findRef(ref) +
        "  el.scrollIntoView({ block: 'center', inline: 'center' });\n" +
        "  const r = el.getBoundingClientRect();\n" +
        "  return { x: r.left + r.width / 2, y: r.top + r.height / 2 };\n" +
        "})()"
}

function scroll(ref, pixels, to) {
    return "(function () {\n" +
        (ref > 0 ? findRef(ref) + "  el.scrollIntoView({ block: 'center' });\n"
         : to === "top" ? "  window.scrollTo(0, 0);\n"
         : to === "bottom" ? "  window.scrollTo(0, document.documentElement.scrollHeight);\n"
         : "  window.scrollBy(0, " + Number(pixels || 0) + ");\n") +
        "  const h = document.documentElement.scrollHeight, y = Math.round(window.scrollY);\n" +
        "  return { ok: true, at: 'Scrolled to ' + y + ' of ' + Math.max(0, h - innerHeight) + ' px.' };\n" +
        "})()"
}

function select(ref, option) {
    return "(function () {\n" + findRef(ref) +
        "  if (el.tagName !== 'SELECT') return { error: 'notselect' };\n" +
        "  const want = " + JSON.stringify(option) + ".trim().toLowerCase();\n" +
        "  const o = [...el.options].find(o => o.value.toLowerCase() === want) ||\n" +
        "            [...el.options].find(o => o.text.trim().toLowerCase() === want) ||\n" +
        "            [...el.options].find(o => o.text.trim().toLowerCase().includes(want));\n" +
        "  if (!o) return { error: 'nooption', options: [...el.options].map(o => o.text.trim()).slice(0, 30) };\n" +
        "  el.value = o.value;\n" +
        "  el.dispatchEvent(new Event('input', { bubbles: true }));\n" +
        "  el.dispatchEvent(new Event('change', { bubbles: true }));\n" +
        "  return { ok: true, chosen: o.text.trim() };\n" +
        "})()"
}

function hasText(text) {
    return "(document.body ? document.body.innerText : '').toLowerCase().includes(" +
        JSON.stringify(String(text).toLowerCase()) + ")"
}


// The requests the page made, from the browser's own timing records (status codes since
// Chromium 109): failed ones first, at most 80 lines.
var network = "(function () {\n" +
"  var all = performance.getEntriesByType('navigation').concat(performance.getEntriesByType('resource'));\n" +
"  if (all.length === 0) return 'No requests recorded for this page.';\n" +
"  var rows = all.map(function (e) {\n" +
"    var s = e.responseStatus || 0;\n" +
"    var kb = e.transferSize ? Math.round(e.transferSize / 102.4) / 10 + ' KB' : (e.transferSize === 0 ? 'cached' : '');\n" +
"    return { bad: s >= 400 || (s === 0 && e.transferSize === 0 && e.decodedBodySize === 0 && e.entryType !== 'navigation'),\n" +
"             line: (s || '—') + ' ' + (e.initiatorType || e.entryType) + ' ' + e.name + ' ' + Math.round(e.duration) + ' ms' + (kb ? ' ' + kb : '') };\n" +
"  });\n" +
"  rows.sort(function (a, b) { return (b.bad ? 1 : 0) - (a.bad ? 1 : 0); });\n" +
"  var out = rows.slice(0, 80).map(function (r) { return r.line; });\n" +
"  if (rows.length > 80) out.push('… ' + (rows.length - 80) + ' more');\n" +
"  return out.join('\\n');\n" +
"})()";

// Records the bodies of the page's fetch and XHR responses (text only, the latest 40, at
// most 20 000 characters each) for browser_network {url}. Injected into the page's own
// world when a document is created (WebView.qml userScripts); the original response is
// untouched (fetch reads a clone).
var recorder = "(function () {\n" +
"  if (window.__skyrixBodies) return;\n" +
"  var list = [];\n" +
"  Object.defineProperty(window, '__skyrixBodies', { value: list, enumerable: false });\n" +
"  var textual = function (type) { return !type || /text|json|xml|javascript|graphql|x-www-form-urlencoded/i.test(type); };\n" +
"  var keep = function (e) { list.push(e); if (list.length > 40) list.shift(); };\n" +
"  var cut = function (t) { t = String(t); return t.length > 20000 ? t.slice(0, 20000) + '\\n… (' + t.length + ' characters in all)' : t; };\n" +
"  var of = window.fetch;\n" +
"  if (of) window.fetch = function (input, init) {\n" +
"    var t0 = Date.now();\n" +
"    var method = (init && init.method) || (input && input.method) || 'GET';\n" +
"    var url = typeof input === 'string' ? input : (input && input.url) || String(input);\n" +
"    var sent = init && typeof init.body === 'string' ? cut(init.body) : '';\n" +
"    return of.apply(this, arguments).then(function (res) {\n" +
"      var type = res.headers.get('content-type') || '';\n" +
"      var e = { kind: 'fetch', method: method.toUpperCase(), url: res.url || url, status: res.status, type: type, ms: Date.now() - t0, sent: sent, body: '' };\n" +
"      keep(e);\n" +
"      if (textual(type)) res.clone().text().then(function (b) { e.body = cut(b); }, function () {});\n" +
"      else e.body = '(binary: ' + type + ')';\n" +
"      return res;\n" +
"    }, function (err) {\n" +
"      keep({ kind: 'fetch', method: method.toUpperCase(), url: url, status: 0, type: '', ms: Date.now() - t0, sent: sent, body: 'failed: ' + err });\n" +
"      throw err;\n" +
"    });\n" +
"  };\n" +
"  var X = window.XMLHttpRequest;\n" +
"  if (X) {\n" +
"    var open = X.prototype.open, send = X.prototype.send;\n" +
"    X.prototype.open = function (m, u) { this.__sx = { method: String(m).toUpperCase(), url: String(u) }; return open.apply(this, arguments); };\n" +
"    X.prototype.send = function (b) {\n" +
"      var x = this, info = x.__sx || { method: 'GET', url: '' }, t0 = Date.now();\n" +
"      x.addEventListener('loadend', function () {\n" +
"        var type = x.getResponseHeader('content-type') || '';\n" +
"        var body = '';\n" +
"        try { body = x.responseType === '' || x.responseType === 'text' ? x.responseText : x.responseType === 'json' ? JSON.stringify(x.response) : '(' + x.responseType + ')'; } catch (e) {}\n" +
"        keep({ kind: 'xhr', method: info.method, url: x.responseURL || info.url, status: x.status, type: type, ms: Date.now() - t0, sent: typeof b === 'string' ? cut(b) : '', body: textual(type) ? cut(body) : '(binary: ' + type + ')' });\n" +
"      });\n" +
"      return send.apply(this, arguments);\n" +
"    };\n" +
"  }\n" +
"})();";

// The recorded fetch/XHR responses whose address contains `filter`, newest first.
function responses(filter) {
    return "(function () {\n" +
        "  var f = " + JSON.stringify(String(filter || "").toLowerCase()) + ";\n" +
        "  var all = (window.__skyrixBodies || []).filter(function (e) { return e.url.toLowerCase().indexOf(f) >= 0; }).reverse();\n" +
        "  if (all.length === 0) return (window.__skyrixBodies ? 'No fetch/XHR response' + (f ? ' matching \"' + f + '\"' : '') + ' since the page loaded.' : 'Responses are recorded from the next page load on: reload the page first.');\n" +
        "  var out = all.slice(0, 5).map(function (e) {\n" +
        "    return e.status + ' ' + e.method + ' ' + e.url + ' (' + e.kind + ', ' + (e.type || 'no type') + ', ' + e.ms + ' ms)' +\n" +
        "      (e.sent ? '\\nRequest body:\\n' + e.sent : '') + '\\nResponse body:\\n' + (e.body || '(empty)');\n" +
        "  });\n" +
        "  if (all.length > 5) out.push('… ' + (all.length - 5) + ' older matching responses; narrow `url`.');\n" +
        "  return out.join('\\n\\n');\n" +
        "})()"
}

// Cookies (those JavaScript can see: not HttpOnly) and the page's local and session storage.
function storageRead(area, key) {
    return "(function () {\n" +
        "  var area = " + JSON.stringify(area || "all") + ", key = " + JSON.stringify(key || "") + ";\n" +
        "  var cut = function (t) { t = String(t); return t.length > 2000 ? t.slice(0, 2000) + '… (' + t.length + ' characters)' : t; };\n" +
        "  var out = [];\n" +
        "  var dump = function (name, pairs) {\n" +
        "    if (key) pairs = pairs.filter(function (p) { return p[0] === key; });\n" +
        "    out.push(name + ' (' + pairs.length + '):' + (pairs.length ? '\\n' + pairs.map(function (p) { return '  ' + p[0] + ' = ' + cut(p[1]); }).join('\\n') : ' none'));\n" +
        "  };\n" +
        "  var store = function (name, get) {\n" +
        "    var s, p = [];\n" +
        "    try { s = get(); } catch (e) { out.push(name + ': not available on this page (' + e.message + ')'); return; }\n" +
        "    for (var i = 0; i < s.length; ++i) { var k = s.key(i); p.push([k, s.getItem(k)]); }\n" +
        "    dump(name, p);\n" +
        "  };\n" +
        "  var plain = function (x) { try { return decodeURIComponent(x); } catch (e) { return x; } };\n" +
        "  if (area === 'all' || area === 'cookies') {\n" +
        "    var jar = []; try { jar = document.cookie ? document.cookie.split(/;\\s*/) : []; } catch (e) {}\n" +
        "    dump('Cookies of ' + (location.host || location.protocol) + ' (HttpOnly ones are not visible to scripts)', jar.map(function (c) { var i = c.indexOf('='); return [plain(c.slice(0, i)), plain(c.slice(i + 1))]; }));\n" +
        "  }\n" +
        "  if (area === 'all' || area === 'local') store('localStorage', function () { return window.localStorage; });\n" +
        "  if (area === 'all' || area === 'session') store('sessionStorage', function () { return window.sessionStorage; });\n" +
        "  return out.join('\\n\\n');\n" +
        "})()"
}

function storageWrite(area, op, key, value) {
    return "(function () {\n" +
        "  var area = " + JSON.stringify(area) + ", op = " + JSON.stringify(op) + ", key = " + JSON.stringify(key || "") + ", value = " + JSON.stringify(value === undefined ? "" : String(value)) + ";\n" +
        "  try {\n" +
        "    if (area === 'cookies') {\n" +
        "      var names = op === 'clear' ? (document.cookie ? document.cookie.split(/;\\s*/).map(function (c) { return c.split('=')[0]; }) : []) : [key];\n" +
        "      if (op === 'set') document.cookie = encodeURIComponent(key) + '=' + encodeURIComponent(value) + '; path=/';\n" +
        "      else names.forEach(function (n) { document.cookie = n + '=; expires=Thu, 01 Jan 1970 00:00:00 GMT; path=/'; });\n" +
        "    } else {\n" +
        "      var s = area === 'session' ? window.sessionStorage : window.localStorage;\n" +
        "      if (op === 'set') s.setItem(key, value); else if (op === 'remove') s.removeItem(key); else s.clear();\n" +
        "    }\n" +
        "    return 'ok';\n" +
        "  } catch (e) { return 'Error: ' + e; }\n" +
        "})()"
}
