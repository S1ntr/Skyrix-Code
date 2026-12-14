.pragma library

// Scripts the agent's browser tools run in a page (WebView.qml). Reading and acting run in an
// isolated world: they see the page's DOM but not its JavaScript, and the page cannot see
// them. The helpers (`lib`) are installed once per document as window.__sx in that world.
//
// Element refs are stable: an element keeps its number for as long as it is on the page, so
// a ref from an older snapshot still works after the page changed around it. A ref whose
// element was replaced by an identical one (a framework re-rendered it) moves to the new one.
//
// What counts as interactive: links, buttons, fields, ARIA widgets, and anything the page made
// clickable itself (a <div> with a click handler shows the hand cursor: answer cards, tiles,
// custom checkboxes), same-origin frames and open shadow roots included.

var lib = String.raw`
(function () {
  if (window.__sx && window.__sx.v === 3) return;
  const sx = { v: 3, ids: new WeakMap(), els: new Map(), keys: new Map(), next: 1, before: null,
               lastChange: 0, observer: null };
  window.__sx = sx;

  const SEMANTIC = 'a[href],button,input:not([type=hidden]),select,textarea,summary,' +
    '[role=button],[role=link],[role=checkbox],[role=radio],[role=switch],[role=tab],' +
    '[role=menuitem],[role=menuitemcheckbox],[role=menuitemradio],[role=option],[role=combobox],' +
    '[role=textbox],[role=searchbox],[role=slider],[role=spinbutton],[role=treeitem],' +
    '[contenteditable=""],[contenteditable=true],[onclick],[tabindex]:not([tabindex="-1"])';
  const CONTAINERS = 'a[href],button,[role=button],[role=link],[role=option],[role=menuitem],[role=tab]';
  const MAX = 400;

  const clip = (t, n) => { t = String(t || '').replace(/\s+/g, ' ').trim(); return t.length > n ? t.slice(0, n) + '…' : t; };
  sx.clip = clip;
  const style = el => { try { return el.ownerDocument.defaultView.getComputedStyle(el); } catch (e) { return null; } };
  const shown = (el, s) => {
    const r = el.getBoundingClientRect();
    if (r.width < 1 || r.height < 1) return false;
    s = s || style(el);
    return !!s && s.visibility !== 'hidden' && s.display !== 'none' && Number(s.opacity) > 0.01;
  };
  const roleOf = (el, pointer) => {
    const r = el.getAttribute('role'); if (r) return r;
    const t = el.tagName.toLowerCase();
    if (t === 'a') return 'link';
    if (t === 'input') {
      const ty = (el.type || 'text').toLowerCase();
      if (ty === 'checkbox' || ty === 'radio' || ty === 'range' || ty === 'file') return ty === 'range' ? 'slider' : ty;
      return ty === 'submit' || ty === 'button' || ty === 'reset' || ty === 'image' ? 'button' : 'textbox';
    }
    if (t === 'textarea') return 'textbox';
    if (t === 'select') return 'combobox';
    if (t === 'button' || t === 'summary') return 'button';
    if (el.isContentEditable) return 'textbox';
    return pointer ? 'clickable' : t;
  };
  const nameOf = el => {
    let n = el.getAttribute('aria-label') || '';
    const by = el.getAttribute('aria-labelledby');
    if (!n && by) n = by.split(/\s+/).map(id => { const x = el.ownerDocument.getElementById(id); return x ? x.innerText : ''; }).join(' ');
    if (!n && el.labels && el.labels.length) n = el.labels[0].innerText;
    if (!n && el.placeholder) n = el.placeholder;
    const field = el.tagName === 'INPUT' || el.tagName === 'TEXTAREA' || el.tagName === 'SELECT';
    if (!n && !field) n = el.innerText || el.textContent || '';
    if (!n) n = el.getAttribute('title') || el.getAttribute('alt') || '';
    if (!n && el.querySelector) {
      const inner = el.querySelector('img[alt],[aria-label],svg title,[title]');
      if (inner) n = inner.getAttribute('alt') || inner.getAttribute('aria-label') || inner.getAttribute('title') || inner.textContent || '';
    }
    if (!n && el.tagName === 'INPUT' && /^(submit|button|reset)$/i.test(el.type)) n = el.value;
    if (!n && field) n = el.name || el.id || '';
    return clip(n, 80);
  };
  sx.nameOf = nameOf;

  // Every element of a root, frames and shadow roots included, in document order.
  const walk = (root, out) => {
    let all;
    try { all = root.querySelectorAll('*'); } catch (e) { return; }
    for (const el of all) {
      out.push(el);
      if (el.shadowRoot) walk(el.shadowRoot, out);
      if (el.tagName === 'IFRAME' || el.tagName === 'FRAME') {
        let d = null; try { d = el.contentDocument; } catch (e) {}
        if (d && d.documentElement) walk(d, out);
      }
    }
  };
  const cursorOf = (el, cache) => {
    if (!el || el.nodeType !== 1) return '';
    if (cache.has(el)) return cache.get(el);
    const s = style(el);
    const c = s ? s.cursor : '';
    cache.set(el, c);
    return c;
  };
  const parentOf = el => el.parentElement || (el.parentNode && el.parentNode.host) || null;

  // The interactive elements that are on screen (shown, not necessarily scrolled into view).
  const candidates = () => {
    const all = []; walk(document, all);
    const cache = new Map(), out = [];
    for (const el of all) {
      if (out.length >= MAX) break;
      if (el === document.body || el === document.documentElement) continue;
      const semantic = el.matches(SEMANTIC);
      let pointer = false;
      if (!semantic) {
        if (cursorOf(el, cache) !== 'pointer') continue;
        const p = parentOf(el);
        if (p && cursorOf(p, cache) === 'pointer') continue; // the clickable thing is its parent
        const box = p && p.closest ? p.closest(CONTAINERS) : null;
        if (box) continue;                                     // a part of a link or a button
        if (!(el.innerText || el.textContent || el.getAttribute('aria-label') || el.querySelector('img,svg'))) continue;
        pointer = true;
      }
      const s = style(el);
      if (!shown(el, s)) continue;
      out.push({ el: el, pointer: pointer });
    }
    return out;
  };

  const keyOf = (el, pointer) => roleOf(el, pointer) + '|' + nameOf(el);
  const refOf = (el, key) => {
    let id = sx.ids.get(el);
    if (!id) { id = sx.next++; sx.ids.set(el, id); sx.els.set(id, el); }
    if (key) sx.keys.set(id, key);
    return id;
  };
  sx.refOf = refOf;

  const lineOf = (el, pointer) => {
    const role = roleOf(el, pointer);
    let line = '[ref=' + refOf(el, keyOf(el, pointer)) + '] ' + role + ' "' + nameOf(el) + '"';
    if (role === 'textbox' || role === 'searchbox' || role === 'combobox' && el.tagName !== 'SELECT') {
      const v = el.isContentEditable ? el.innerText : el.value;
      line += ' value="' + clip(v, 60) + '"';
    }
    if (el.tagName === 'SELECT') { const o = el.options[el.selectedIndex]; line += ' value="' + clip(o ? o.text : '', 60) + '"'; }
    if (el.type === 'checkbox' || el.type === 'radio') line += el.checked ? ' checked' : ' unchecked';
    const ac = el.getAttribute('aria-checked'); if (ac === 'true' || ac === 'mixed') line += ' checked';
    if (el.getAttribute('aria-selected') === 'true') line += ' selected';
    if (el.getAttribute('aria-pressed') === 'true') line += ' pressed';
    const ex = el.getAttribute('aria-expanded'); if (ex) line += ex === 'true' ? ' expanded' : ' collapsed';
    if (el.disabled || el.getAttribute('aria-disabled') === 'true') line += ' disabled';
    if (el.tagName === 'A') line += ' -> ' + clip(el.getAttribute('href'), 80);
    return line;
  };

  const textLines = () => {
    const t = document.body ? document.body.innerText : '';
    return t.split('\n').map(l => l.replace(/\s+/g, ' ').trim()).filter(l => l.length > 0);
  };

  // Everything the snapshot shows; refs are (re)assigned on the way.
  sx.state = () => {
    for (const [id, el] of sx.els) if (!el.isConnected) { sx.els.delete(id); }
    const lines = candidates().map(c => lineOf(c.el, c.pointer));
    return { url: location.href, title: document.title, lines: lines, text: textLines() };
  };

  sx.snapshot = () => {
    const st = sx.state();
    const captcha = [...document.querySelectorAll('iframe[src],div[class],div[id]')].some(e =>
      /recaptcha|hcaptcha|turnstile|challenges\.cloudflare|arkoselabs|funcaptcha|captcha/i.test((e.src || '') + ' ' + (e.className || '') + ' ' + (e.id || '')));
    return { title: st.title, url: st.url, elements: st.lines.join('\n'), captcha: captcha,
             text: (t => t.length > 8000 ? t.slice(0, 8000) + '…' : t)(st.text.join('\n')) };
  };

  // Element ref, or why there is none. A ref whose element left the page moves to the one
  // element that now has the same role and name (re-rendered by the page).
  sx.find = ref => {
    let el = sx.els.get(ref);
    if (!el) return { error: sx.next > 1 ? 'unknown' : 'nosnapshot' };
    if (el.isConnected && shown(el)) return { el: el };
    const key = sx.keys.get(ref);
    if (key) {
      const same = candidates().filter(c => keyOf(c.el, c.pointer) === key && !sx.ids.get(c.el));
      const again = candidates().filter(c => keyOf(c.el, c.pointer) === key);
      const pick = same.length === 1 ? same[0] : again.length === 1 ? again[0] : null;
      if (pick) { sx.els.set(ref, pick.el); sx.ids.set(pick.el, ref); return { el: pick.el, moved: true }; }
    }
    return { error: el.isConnected ? 'hidden' : 'stale' };
  };

  // Elements whose name or text is text: exact matches first, then ones that start with it,
  // then ones that contain it. Interactive elements before others.
  sx.byText = (text) => {
    const want = clip(text, 400).toLowerCase();
    if (!want) return [];
    const score = t => { t = clip(t, 400).toLowerCase(); return t === want ? 3 : t.startsWith(want) ? 2 : t.includes(want) ? 1 : 0; };
    const hits = [];
    for (const c of candidates()) {
      const s = Math.max(score(nameOf(c.el)), score(c.el.innerText || c.el.value || ''));
      if (s > 0) hits.push({ el: c.el, pointer: c.pointer, s: s + 10 });
    }
    if (!hits.some(h => h.s === 13)) {
      // Any shown element whose own text is it (the smallest one holding the text).
      const all = []; walk(document, all);
      for (const el of all) {
        if (el.children.length > 3 || el === document.body || el === document.documentElement) continue;
        const s = score(el.innerText || '');
        if (s < 2 || !shown(el)) continue;
        if ([...el.children].some(ch => score(ch.innerText || '') >= s)) continue;
        hits.push({ el: el, pointer: false, s: s });
      }
    }
    hits.sort((a, b) => b.s - a.s);
    const best = hits.length ? hits[0].s : 0;
    return hits.filter(h => h.s === best).map(h => h.el);
  };

  // Where an element is, in the top window's viewport (frames add their offset).
  const offset = el => {
    let x = 0, y = 0, w = el.ownerDocument.defaultView;
    while (w && w !== window) {
      const f = w.frameElement; if (!f) break;
      const r = f.getBoundingClientRect();
      x += r.left + f.clientLeft; y += r.top + f.clientTop;
      w = f.ownerDocument.defaultView;
    }
    return { x: x, y: y };
  };
  // What is under a point of the top window's viewport, through frames and shadow roots.
  sx.hit = (x, y) => {
    let doc = document, hit = null;
    for (let depth = 0; depth < 8; ++depth) {
      let h = doc.elementFromPoint(x, y);
      while (h && h.shadowRoot) { const d = h.shadowRoot.elementFromPoint(x, y); if (!d || d === h) break; h = d; }
      if (h && (h.tagName === 'IFRAME' || h.tagName === 'FRAME')) {
        let d = null; try { d = h.contentDocument; } catch (e) {}
        if (d) { const r = h.getBoundingClientRect(); x -= r.left + h.clientLeft; y -= r.top + h.clientTop; doc = d; continue; }
      }
      hit = h; break;
    }
    return hit;
  };
  const within = (hit, el) => {
    for (let e = hit; e; e = e.parentElement || (e.parentNode && e.parentNode.host) || null) if (e === el) return true;
    return false;
  };
  sx.label = el => {
    if (!el) return 'nothing';
    const n = nameOf(el);
    const cls = typeof el.className === 'string' && el.className.trim() ? '.' + el.className.trim().split(/\s+/).slice(0, 2).join('.') : '';
    return el.tagName.toLowerCase() + cls + (n ? ' "' + clip(n, 50) + '"' : '');
  };

  // Scrolls el into view and finds a point of it that is not covered by something else.
  // {x, y}: in the top viewport, CSS px; covered: what is on top of it when nothing is free.
  sx.point = el => {
    el.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
    const o = offset(el);
    const rects = [...el.getClientRects()].filter(r => r.width >= 1 && r.height >= 1);
    if (!rects.length) rects.push(el.getBoundingClientRect());
    let top = null;
    for (const r of rects) {
      for (const [fx, fy] of [[0.5, 0.5], [0.25, 0.5], [0.75, 0.5], [0.5, 0.25], [0.5, 0.75], [0.15, 0.15], [0.85, 0.85]]) {
        const x = o.x + r.left + r.width * fx, y = o.y + r.top + r.height * fy;
        if (x < 0 || y < 0 || x >= innerWidth || y >= innerHeight) continue;
        const h = sx.hit(x, y);
        if (h && within(h, el)) return { x: x, y: y, free: true };
        if (!top) top = h;
      }
    }
    const r = rects[0];
    return { x: o.x + r.left + r.width / 2, y: o.y + r.top + r.height / 2, free: false, covered: sx.label(top) };
  };

  // A click made of events, for when real input cannot reach the element.
  sx.fire = el => {
    const r = el.getBoundingClientRect();
    const w = el.ownerDocument.defaultView;
    const o = { bubbles: true, cancelable: true, composed: true, view: w, button: 0,
                clientX: r.left + r.width / 2, clientY: r.top + r.height / 2 };
    const down = Object.assign({}, o, { buttons: 1 });
    const P = w.PointerEvent || w.MouseEvent, M = w.MouseEvent;
    el.dispatchEvent(new P('pointerover', Object.assign({ pointerType: 'mouse', isPrimary: true }, o)));
    el.dispatchEvent(new M('mouseover', o));
    el.dispatchEvent(new P('pointerdown', Object.assign({ pointerType: 'mouse', isPrimary: true }, down)));
    el.dispatchEvent(new M('mousedown', down));
    if (el.focus) el.focus({ preventScroll: true });
    el.dispatchEvent(new P('pointerup', Object.assign({ pointerType: 'mouse', isPrimary: true }, o)));
    el.dispatchEvent(new M('mouseup', o));
    if (typeof el.click === 'function') el.click(); else el.dispatchEvent(new M('click', o));
  };

  // Remembers the page as it is, before an action: changes() tells what the action did.
  sx.mark = () => {
    sx.before = sx.state();
    sx.lastChange = performance.now();
    if (sx.observer) sx.observer.disconnect();
    sx.observer = new MutationObserver(() => { sx.lastChange = performance.now(); });
    sx.observer.observe(document, { subtree: true, childList: true, attributes: true, characterData: true });
  };
  // ms since the page last changed (the action's effects have settled when it stays quiet).
  sx.quiet = () => performance.now() - sx.lastChange;
  sx.changes = () => {
    if (sx.observer) { sx.observer.disconnect(); sx.observer = null; }
    const b = sx.before; sx.before = null;
    const now = sx.state();
    if (!b) return { fresh: true, url: now.url, title: now.title };
    const diff = (x, y) => { const s = new Set(y); return x.filter(l => !s.has(l)); };
    const refOfLine = l => (l.match(/^\[ref=(\d+)\]/) || [])[1];
    const goneLines = diff(b.lines, now.lines), newLines = diff(now.lines, b.lines);
    const newRefs = new Map(newLines.map(l => [refOfLine(l), l]));
    const changed = [], removed = [];
    for (const l of goneLines) { const r = refOfLine(l); if (newRefs.has(r)) { changed.push(newRefs.get(r)); newRefs.delete(r); } else removed.push(l); }
    return { url: now.url, title: now.title, urlChanged: now.url !== b.url,
             added: [...newRefs.values()], changed: changed, removed: removed,
             textAdded: diff(now.text, b.text), textRemoved: diff(b.text, now.text) };
  };
})();
`;

// A script that runs `body` with the helpers in place (`sx`), as one expression.
function run(body) {
    return "(function () {\n" + lib + "\nconst sx = window.__sx;\n" + body + "\n})()"
}

var snapshot = run("return sx.snapshot();")

// Why an action on element `ref` failed, for the model.
function refError(error, ref) {
    if (error === "nosnapshot") return "Take a browser_snapshot first: it numbers the elements."
    if (error === "unknown") return "There is no element " + ref + " on this page. Take a browser_snapshot to see the elements."
    if (error === "hidden") return "Element " + ref + " is not visible now (hidden or collapsed). Take a browser_snapshot to see what is."
    return "Element " + ref + " is not on the page any more: take a new browser_snapshot."
}

// The element an action is for: `ref`, or the one whose text is `text`, or (x, y in CSS px
// of the viewport) the one under that point. Leaves `el` (and `how`) or returns an error.
function target(args) {
    const ref = Number(args.ref || 0)
    if (ref > 0)
        return "  const found = sx.find(" + ref + ");\n" +
               "  if (found.error) return { error: found.error };\n" +
               "  const el = found.el;\n" +
               "  const how = '';\n"
    if (args.text !== undefined && String(args.text).length > 0)
        return "  const matches = sx.byText(" + JSON.stringify(String(args.text)) + ");\n" +
               "  if (!matches.length) return { error: 'notext' };\n" +
               "  const el = matches[0];\n" +
               "  const how = matches.length > 1 ? 'the first of ' + matches.length + ' matches; others: ' +\n" +
               "    matches.slice(1, 6).map(m => 'ref ' + sx.refOf(m) + ' ' + sx.label(m)).join(', ') : '';\n"
    return "  const el = sx.hit(" + Number(args.x) + ", " + Number(args.y) + ");\n" +
           "  if (!el) return { error: 'nopoint' };\n" +
           "  const how = '';\n"
}

// Finds the element and where to click it (scrolled into view): {ref, label, x, y, free,
// covered}, or {error}. Marks the page so the action's changes can be told afterwards.
// `atPoint`: the element under (x, y), clicked right there (nothing scrolls).
function aim(args, atPoint) {
    return run(target(args) +
        (atPoint ? "  const p = { x: " + Number(args.x) + ", y: " + Number(args.y) + ", free: true };\n"
                 : "  const p = sx.point(el);\n") +
        "  sx.mark();\n" +
        "  sx.aimed = el;\n" +
        "  return { ref: sx.refOf(el), label: sx.label(el), how: how, x: p.x, y: p.y, free: p.free, covered: p.covered || '',\n" +
        "           tag: el.tagName, field: el.tagName === 'INPUT' || el.tagName === 'TEXTAREA' || el.isContentEditable };")
}

// The aimed element clicked by events (real input could not reach it).
var fireAimed = run("  if (!sx.aimed || !sx.aimed.isConnected) return false;\n  sx.fire(sx.aimed);\n  return true;")

var mark = run("sx.mark(); return true;")
var quiet = run("return sx.quiet();")
var changes = run("return sx.changes();")

// Types into the aimed element (or the focused one): replaces its text unless `append`.
// Through the editing commands (as typed: frameworks and editors see real input events);
// a field that refuses them gets its value set the way frameworks still notice.
function typeAimed(text, append) {
    return run(
        "  const el = sx.aimed || document.activeElement;\n" +
        "  if (!el || !el.isConnected) return { error: 'stale' };\n" +
        "  const text = " + JSON.stringify(String(text)) + ";\n" +
        "  const field = el.tagName === 'INPUT' || el.tagName === 'TEXTAREA';\n" +
        "  if (!field && !el.isContentEditable) return { error: 'notfield', label: sx.label(el) };\n" +
        "  el.focus({ preventScroll: true });\n" +
        "  const doc = el.ownerDocument;\n" +
        (append ?
        "  if (field) { try { el.setSelectionRange(el.value.length, el.value.length); } catch (e) {} }\n" +
        "  else { const r = doc.createRange(); r.selectNodeContents(el); r.collapse(false); const s = doc.getSelection(); s.removeAllRanges(); s.addRange(r); }\n"
        :
        "  if (field) { try { el.select(); } catch (e) {} }\n" +
        "  else { const r = doc.createRange(); r.selectNodeContents(el); const s = doc.getSelection(); s.removeAllRanges(); s.addRange(r); }\n") +
        "  const before = field ? el.value : el.innerText;\n" +
        "  let done = false;\n" +
        "  try { done = text.length > 0 ? doc.execCommand('insertText', false, text) : doc.execCommand('delete', false); } catch (e) {}\n" +
        "  const want = " + (append ? "before + text" : "text") + ";\n" +
        "  const now = field ? el.value : el.innerText;\n" +
        "  if (!done || (field && now !== want)) {\n" +
        "    if (field) {\n" +
        "      const proto = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;\n" +
        "      const set = Object.getOwnPropertyDescriptor(proto, 'value');\n" +
        "      if (set && set.set) set.set.call(el, want); else el.value = want;\n" +
        "    } else el.textContent = want;\n" +
        "    el.dispatchEvent(new InputEvent('input', { bubbles: true, inputType: 'insertText', data: text }));\n" +
        "  }\n" +
        "  el.dispatchEvent(new Event('change', { bubbles: true }));\n" +
        "  return { ok: true, value: sx.clip(field ? el.value : el.innerText, 80) };")
}

// Enter by events, for a page real keys cannot reach: submits the field's form.
var submitAimed = run(
    "  const el = sx.aimed || document.activeElement;\n" +
    "  if (!el) return false;\n" +
    "  const opts = { key: 'Enter', code: 'Enter', keyCode: 13, which: 13, bubbles: true, cancelable: true };\n" +
    "  const go = el.dispatchEvent(new KeyboardEvent('keydown', opts));\n" +
    "  el.dispatchEvent(new KeyboardEvent('keypress', opts));\n" +
    "  el.dispatchEvent(new KeyboardEvent('keyup', opts));\n" +
    "  if (go && el.form) { if (el.form.requestSubmit) el.form.requestSubmit(); else el.form.submit(); }\n" +
    "  return true;")

// A key or a combination made of events, for a page that is not on screen (real keys do
// not reach it). Runs in the page's own world, so keyCode and which are what the page's
// handlers read. A character types into the focused field; Enter submits its form.
function pressKeys(keys) {
    return "(function () {\n" +
        "  const keys = " + JSON.stringify(String(keys)) + ";\n" +
        "  const parts = keys.length === 1 ? [keys] : keys.endsWith('++') ? keys.slice(0, -2).split('+').concat(['+']) : keys.split('+');\n" +
        "  const last = parts.pop();\n" +
        "  const mods = parts.map(p => p.trim().toLowerCase());\n" +
        "  const ctrl = mods.some(m => m === 'ctrl' || m === 'control'), alt = mods.some(m => m === 'alt' || m === 'option'),\n" +
        "        meta = mods.some(m => m === 'meta' || m === 'cmd' || m === 'command'), shift = mods.includes('shift');\n" +
        "  const names = { enter: 'Enter', return: 'Enter', esc: 'Escape', escape: 'Escape', tab: 'Tab', space: ' ', spacebar: ' ',\n" +
        "    backspace: 'Backspace', delete: 'Delete', del: 'Delete', up: 'ArrowUp', down: 'ArrowDown', left: 'ArrowLeft', right: 'ArrowRight',\n" +
        "    arrowup: 'ArrowUp', arrowdown: 'ArrowDown', arrowleft: 'ArrowLeft', arrowright: 'ArrowRight', pageup: 'PageUp', pagedown: 'PageDown',\n" +
        "    pgup: 'PageUp', pgdown: 'PageDown', home: 'Home', end: 'End' };\n" +
        "  const char = last.length === 1;\n" +
        "  const key = char ? last : names[last.trim().toLowerCase()] || (/^f\\d{1,2}$/i.test(last) ? last.toUpperCase() : null);\n" +
        "  if (!key) return 'notakey';\n" +
        "  const codes = { Enter: 13, Escape: 27, Tab: 9, ' ': 32, Backspace: 8, Delete: 46, ArrowUp: 38, ArrowDown: 40, ArrowLeft: 37,\n" +
        "    ArrowRight: 39, PageUp: 33, PageDown: 34, Home: 36, End: 35 };\n" +
        "  const keyCode = codes[key] || (char ? key.toUpperCase().charCodeAt(0) : 0);\n" +
        "  const code = char ? (/[a-z]/i.test(key) ? 'Key' + key.toUpperCase() : /\\d/.test(key) ? 'Digit' + key : key) : key === ' ' ? 'Space' : key;\n" +
        "  let el = document.activeElement || document.body;\n" +
        "  while (el && el.tagName === 'IFRAME') { try { el = el.contentDocument.activeElement || el.contentDocument.body; } catch (e) { break; } }\n" +
        "  const make = type => {\n" +
        "    const ev = new KeyboardEvent(type, { key: key, code: code, bubbles: true, cancelable: true, composed: true,\n" +
        "                                         ctrlKey: ctrl, altKey: alt, metaKey: meta, shiftKey: shift || (char && key !== key.toLowerCase()) });\n" +
        "    Object.defineProperty(ev, 'keyCode', { get: () => type === 'keypress' && char ? key.charCodeAt(0) : keyCode });\n" +
        "    Object.defineProperty(ev, 'which', { get: () => type === 'keypress' && char ? key.charCodeAt(0) : keyCode });\n" +
        "    return ev;\n" +
        "  };\n" +
        "  const field = el && (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA' || el.isContentEditable);\n" +
        "  const go = el.dispatchEvent(make('keydown'));\n" +
        "  if (go && char && !ctrl && !alt && !meta) {\n" +
        "    if (el.dispatchEvent(make('keypress')) && field) el.ownerDocument.execCommand('insertText', false, key);\n" +
        "  } else if (go && key === 'Enter') {\n" +
        "    if (el.dispatchEvent(make('keypress'))) {\n" +
        "      if (el.tagName === 'INPUT' && el.form) { if (el.form.requestSubmit) el.form.requestSubmit(); else el.form.submit(); }\n" +
        "      else if (el.tagName === 'TEXTAREA' || el.isContentEditable) el.ownerDocument.execCommand('insertParagraph');\n" +
        "      else if (el.tagName === 'A' || el.tagName === 'BUTTON') el.click();\n" +
        "    }\n" +
        "  } else if (go && field && (key === 'Backspace' || key === 'Delete')) {\n" +
        "    el.ownerDocument.execCommand(key === 'Backspace' ? 'delete' : 'forwardDelete');\n" +
        "  } else if (go && ctrl && key.toLowerCase() === 'a' && field) {\n" +
        "    el.ownerDocument.execCommand('selectAll');\n" +
        "  } else if (go && key === ' ' && (el.tagName === 'BUTTON' || el.type === 'checkbox' || el.type === 'radio')) {\n" +
        "    el.click();\n" +
        "  }\n" +
        "  el.dispatchEvent(make('keyup'));\n" +
        "  return 'ok';\n" +
        "})()"
}

// Runs in the page's own world, so the agent can read the app's state. The value of the
// last expression comes back as JSON. A function is called; a Promise (or `await` in the
// script) is waited for: the answer is then "\u0001pending:<id>" and evalResult(id) polls it.
function evaluate(script) {
    return "(function () {\n" +
        "  const ser = v => {\n" +
        "    const seen = new WeakSet();\n" +
        "    let out;\n" +
        "    try {\n" +
        "      out = JSON.stringify(v === undefined ? null : v, (k, x) => {\n" +
        "        if (typeof Node !== 'undefined' && x instanceof Node) return '<' + x.nodeName.toLowerCase() + '>';\n" +
        "        if (typeof x === 'object' && x !== null) { if (seen.has(x)) return '[circular]'; seen.add(x); }\n" +
        "        return typeof x === 'function' ? '[function]' : typeof x === 'bigint' ? String(x) : x;\n" +
        "      });\n" +
        "    } catch (e) { out = JSON.stringify(String(v)); }\n" +
        "    out = out === undefined ? 'null' : out;\n" +
        "    return out.length > 20000 ? out.slice(0, 20000) + '…' : out;\n" +
        "  };\n" +
        "  const src = " + JSON.stringify(String(script)) + ";\n" +
        "  let v;\n" +
        "  try { v = (0, eval)(src); }\n" +
        "  catch (e) {\n" +
        "    if (!(e instanceof SyntaxError) || !/\\bawait\\b|\\breturn\\b/.test(src)) return 'Error: ' + e;\n" +
        "    try { v = (0, eval)('(async () => (' + src + '\\n))()'); }\n" +
        "    catch (e2) {\n" +
        "      try { v = (0, eval)('(async () => {' + src + '\\n})()'); } catch (e3) { return 'Error: ' + e3; }\n" +
        "    }\n" +
        "  }\n" +
        "  try { if (typeof v === 'function') v = v(); } catch (e) { return 'Error: ' + e; }\n" +
        "  if (v && typeof v.then === 'function') {\n" +
        "    if (!window.__sxEval) Object.defineProperty(window, '__sxEval', { value: {}, enumerable: false });\n" +
        "    const id = String(Date.now()) + String(Math.random()).slice(2, 8);\n" +
        "    window.__sxEval[id] = null;\n" +
        "    v.then(x => { window.__sxEval[id] = ser(x); }, e => { window.__sxEval[id] = 'Error: ' + (e && e.message ? e.message : e); });\n" +
        "    return '\\u0001pending:' + id;\n" +
        "  }\n" +
        "  return ser(v);\n" +
        "})()"
}
// The settled value of a pending evaluate() (null while it is not settled).
function evalResult(id) {
    return "(function () {\n" +
        "  const box = window.__sxEval; const id = " + JSON.stringify(id) + ";\n" +
        "  if (!box || !(id in box)) return 'Error: the page was reloaded before the Promise settled.';\n" +
        "  const v = box[id]; if (v !== null) delete box[id];\n" +
        "  return v;\n" +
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
    out += r.elements.length > 0
        ? "Interactive elements (act on them by ref; a ref stays valid while its element is on the page;\n" +
          "\"clickable\" = an element the page made clickable itself):\n" + r.elements + "\n\n"
        : "No interactive elements.\n\n"
    out += "Text:\n" + (r.text.length > 0 ? r.text : "(empty)")
    if (consoleLines.length > 0)
        out += "\n\nConsole (latest):\n" + consoleLines.join("\n")
    if (r.captcha)
        out += "\n\nA CAPTCHA is on this page. Do not try to solve or get around it: ask the user to " +
               "solve it in the browser panel (with ask_user where you have it), then take a new snapshot."
    return out
}

// What an action changed on the page, from changes(): new, changed and removed elements and
// the text that appeared or went away. Long lists are cut; a new page is described whole by
// the caller.
function describeChanges(c) {
    const cut = (list, n) => list.length > n ? list.slice(0, n).concat(["… " + (list.length - n) + " more"]) : list
    const cutText = (list, chars) => {
        let out = [], used = 0
        for (const l of list) {
            if (used + l.length > chars) { out.push("… " + (list.length - out.length) + " more lines"); break }
            out.push(l); used += l.length
        }
        return out
    }
    let parts = []
    if (c.urlChanged) parts.push("The address is now " + c.url + (c.title ? " (“" + c.title + "”)" : "") + ".")
    if (c.textAdded.length) parts.push("New text:\n" + cutText(c.textAdded, 1500).map(l => "+ " + l).join("\n"))
    if (c.textRemoved.length) parts.push("Text gone:\n" + cutText(c.textRemoved, 600).map(l => "- " + l).join("\n"))
    if (c.added.length) parts.push("New elements:\n" + cut(c.added, 40).join("\n"))
    if (c.changed.length) parts.push("Changed elements:\n" + cut(c.changed, 30).join("\n"))
    if (c.removed.length) parts.push("Elements gone:\n" + cut(c.removed, 20).join("\n"))
    if (parts.length === 0)
        return "No text or element on the page changed. If you expected a change, check with browser_screenshot " +
               "(a change of colour or style shows only there) or try another element."
    return parts.join("\n\n")
}

// Scrolls the page by `pixels` (or to `to`: top, bottom), or element `ref` into view. A page
// that does not scroll itself (an app with its own scrolling pane) scrolls that pane.
function scroll(ref, pixels, to) {
    return run(
        (ref > 0 ? "  const found = sx.find(" + Number(ref) + ");\n" +
                   "  if (found.error) return { error: found.error };\n" +
                   "  found.el.scrollIntoView({ block: 'center', behavior: 'instant' });\n"
         : "  const dy = " + JSON.stringify(to === "top" ? "top" : to === "bottom" ? "bottom" : Number(pixels || 0)) + ";\n" +
           "  const page = document.scrollingElement || document.documentElement;\n" +
           "  const pane = () => {\n" +
           "    for (let e = sx.hit(innerWidth / 2, innerHeight / 2); e && e !== document.body && e !== document.documentElement; e = e.parentElement) {\n" +
           "      const s = getComputedStyle(e);\n" +
           "      if (/(auto|scroll|overlay)/.test(s.overflowY) && e.scrollHeight > e.clientHeight + 1) return e;\n" +
           "    }\n" +
           "    return null;\n" +
           "  };\n" +
           "  let box = page.scrollHeight > innerHeight + 1 ? page : (pane() || page);\n" +
           "  const by = d => { const was = box.scrollTop; box.scrollTop = d === 'top' ? 0 : d === 'bottom' ? box.scrollHeight : was + d; return box.scrollTop !== was; };\n" +
           "  if (!by(dy) && box === page) { const p = pane(); if (p) { box = p; by(dy); } }\n") +
        "  const b = document.scrollingElement || document.documentElement;\n" +
        "  return { ok: true, at: 'Scrolled to ' + Math.round(b.scrollTop) + ' of ' + Math.max(0, b.scrollHeight - innerHeight) + ' px.' };")
}

function select(ref, option) {
    return run(
        "  const found = sx.find(" + Number(ref) + ");\n" +
        "  if (found.error) return { error: found.error };\n" +
        "  const el = found.el;\n" +
        "  if (el.tagName !== 'SELECT') return { error: 'notselect' };\n" +
        "  const want = " + JSON.stringify(String(option)) + ".trim().toLowerCase();\n" +
        "  const o = [...el.options].find(o => o.value.toLowerCase() === want) ||\n" +
        "            [...el.options].find(o => o.text.trim().toLowerCase() === want) ||\n" +
        "            [...el.options].find(o => o.text.trim().toLowerCase().includes(want));\n" +
        "  if (!o) return { error: 'nooption', options: [...el.options].map(o => o.text.trim()).slice(0, 30) };\n" +
        "  sx.mark();\n" +
        "  el.focus({ preventScroll: true });\n" +
        "  el.value = o.value;\n" +
        "  el.dispatchEvent(new Event('input', { bubbles: true }));\n" +
        "  el.dispatchEvent(new Event('change', { bubbles: true }));\n" +
        "  return { ok: true, chosen: o.text.trim() };")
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
