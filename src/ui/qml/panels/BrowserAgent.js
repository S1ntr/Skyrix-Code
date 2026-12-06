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
// Starts picking: an outline follows the pointer; a click takes the element without the
// page seeing the click; Esc cancels. The result waits in window.__skyrixPick.
var pickStart = "(function () {\n" +
"  if (window.__skyrixPickStop) window.__skyrixPickStop();\n" +
"  window.__skyrixPick = null;\n" +
"  const box = document.createElement('div');\n" +
"  box.style.cssText = 'position:fixed;pointer-events:none;z-index:2147483647;border:1.5px solid #3B8BFF;' +\n" +
"    'background:rgba(59,139,255,0.08);border-radius:3px;transition:all 60ms ease-out;display:none';\n" +
"  const tag = document.createElement('div');\n" +
"  tag.style.cssText = 'position:fixed;pointer-events:none;z-index:2147483647;font:500 11px/1.6 system-ui,sans-serif;' +\n" +
"    'color:#fff;background:#3B8BFF;padding:0 6px;border-radius:3px;display:none;white-space:nowrap';\n" +
"  document.documentElement.append(box, tag);\n" +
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
"  let current = null;\n" +
"  const move = ev => {\n" +
"    const el = document.elementFromPoint(ev.clientX, ev.clientY);\n" +
"    if (!el || el === current) return;\n" +
"    current = el;\n" +
"    const r = el.getBoundingClientRect();\n" +
"    Object.assign(box.style, { display: 'block', left: r.left + 'px', top: r.top + 'px', width: r.width + 'px', height: r.height + 'px' });\n" +
"    tag.textContent = selectorOf(el).split(' > ').pop() + '  ' + Math.round(r.width) + '×' + Math.round(r.height);\n" +
"    Object.assign(tag.style, { display: 'block', left: Math.max(0, r.left) + 'px', top: Math.max(0, r.top - 19) + 'px' });\n" +
"  };\n" +
"  const swallow = ev => { ev.preventDefault(); ev.stopPropagation(); };\n" +
"  const click = ev => {\n" +
"    swallow(ev);\n" +
"    const el = current || document.elementFromPoint(ev.clientX, ev.clientY);\n" +
"    if (!el) return;\n" +
"    const text = (el.innerText || el.value || el.getAttribute('aria-label') || el.alt || '').replace(/\\s+/g, ' ').trim();\n" +
"    const html = el.outerHTML.replace(/\\s+/g, ' ');\n" +
"    window.__skyrixPick = { selector: selectorOf(el), text: text.slice(0, 160), html: html.slice(0, 400),\n" +
"                            url: location.href };\n" +
"    stop();\n" +
"  };\n" +
"  const key = ev => { if (ev.key === 'Escape') { swallow(ev); window.__skyrixPick = { cancelled: true }; stop(); } };\n" +
"  const stop = () => {\n" +
"    removeEventListener('mousemove', move, true);\n" +
"    for (const t of ['click', 'mousedown', 'mouseup', 'pointerdown', 'pointerup']) removeEventListener(t, t === 'click' ? click : swallow, true);\n" +
"    removeEventListener('keydown', key, true);\n" +
"    box.remove(); tag.remove();\n" +
"    window.__skyrixPickStop = null;\n" +
"  };\n" +
"  addEventListener('mousemove', move, true);\n" +
"  for (const t of ['click', 'mousedown', 'mouseup', 'pointerdown', 'pointerup']) addEventListener(t, t === 'click' ? click : swallow, true);\n" +
"  addEventListener('keydown', key, true);\n" +
"  window.__skyrixPickStop = stop;\n" +
"  return true;\n" +
"})()";

// Takes the picked element (once), or null while the user is still pointing.
var pickPoll = "(function () { const p = window.__skyrixPick; window.__skyrixPick = null; return p; })()";
var pickStop = "(function () { if (window.__skyrixPickStop) window.__skyrixPickStop(); return true; })()";

// The picked element as a message part the user can edit before sending.
function pickedText(p) {
    const where = /^(data|about|blob):/.test(p.url) ? "on the page" : "in " + p.url
    let out = "Element " + where + ": `" + p.selector + "`"
    if (p.text.length > 0) out += " (“" + p.text + "”)"
    out += "\n```html\n" + p.html + "\n```\n"
    return out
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
