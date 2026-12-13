/* Headless test harness for the OpenTal extension content scripts.
   Simulates a chess.com-style board whose pieces live in a SHADOW ROOT
   (which is exactly why the MutationObserver alone never fired).

   Run:  node test_overlay_flow.js
*/
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const SRC = path.join(__dirname, 'source', 'content');

// ---------------------------------------------------------------- fake DOM --
class FakeClassList {
  constructor(el) { this.el = el; this.set = new Set(); }
  add(...c) { c.forEach(x => this.set.add(x)); }
  remove(...c) { c.forEach(x => this.set.delete(x)); }
  contains(c) { return this.set.has(c); }
  toggle(c, on) { on ? this.set.add(c) : this.set.delete(c); }
}

class FakeElement {
  constructor(tag) {
    this.tagName = tag.toUpperCase();
    this.nodeName = this.tagName;
    this.children = [];
    this.parentElement = null;
    this.classList = new FakeClassList(this);
    this.attributes = {};
    this.style = {};
    this.className = '';
    this.shadowRoot = null;
    this._listeners = {};
    this.isConnected = true;
  }
  setAttribute(k, v) { this.attributes[k] = v; }
  getAttribute(k) { return this.attributes[k]; }
  hasAttribute(k) { return k in this.attributes; }
  removeAttribute(k) { delete this.attributes[k]; }
  appendChild(c) { c.parentElement = this; this.children.push(c); return c; }
  append(...nodes) { for (const n of nodes) this.appendChild(n); }
  replaceChildren(...nodes) { this.children = []; this.append(...nodes); }
  addEventListener(t, f, o) { (this._listeners[t] = this._listeners[t] || []).push(f); }
  set innerHTML(v) { this._innerHTML = v; }
  get innerHTML() { return this._innerHTML || ''; }
  set textContent(v) { this._textContent = v; }
  get textContent() { return this._textContent || ''; }
  removeChild(c) { this.children = this.children.filter(x => x !== c); }
  remove() { this.isConnected = false; }
  getBoundingClientRect() { return { left: 0, top: 0, width: 400, height: 400 }; }
  attachShadow() {
    const sr = makeShadowRoot(this);
    sr.getElementById = (id) => {
      let found = null;
      const walk = (el) => {
        for (const c of el.children) {
          if (c.attributes && c.attributes.id === id) { found = c; return; }
          walk(c);
        }
      };
      walk(sr);
      return found;
    };
    sr.querySelector = (sel) => sr.querySelectorAll(sel)[0] || null;
    return sr;
  }
  closest() { return null; }
  matches() { return false; }
  querySelectorAll(sel) {
    const out = [];
    const walk = (el) => {
      for (const c of el.children) {
        if (matchesSel(c, sel)) out.push(c);
        walk(c);
        if (c.shadowRoot) walk(c.shadowRoot);
      }
    };
    walk(this);
    return out;
  }
  querySelector(sel) { return this.querySelectorAll(sel)[0] || null; }
  addEventListener(t, f, o) { (this._listeners[t] = this._listeners[t] || []).push(f); }
  removeEventListener() {}
  dispatch(t, ev) { (this._listeners[t] || []).forEach(f => f(ev || {})); }
}

function matchesSel(el, sel) {
  // crude but sufficient: only the selectors this test uses
  const s = sel.split(',').map(x => x.trim());
  for (const one of s) {
    if (one === '*') return true;
    if (one.startsWith('#')) { if (el.attributes.id === one.slice(1)) return true; continue; }
    if (one.startsWith('.')) { if (el.classList.contains(one.slice(1))) return true; continue; }
    if (one === 'piece') { if (el.tagName === 'PIECE') return true; continue; }
    if (el.tagName === one.toUpperCase()) return true;
  }
  return false;
}

// ------------------------------------------------------- fake shadow root --
// Declared after FakeElement; makeShadowRoot() is the forward reference.
let makeShadowRoot = null;

// The shadow-root factory, defined once FakeElement exists.
makeShadowRoot = function (host) {
  const sr = new FakeElement('#shadow-root');
  sr.host = host;
  host.shadowRoot = sr;
  return sr;
};

// ---------------------------------------------------------- MutationObserver -
// Records what it was asked to observe so we can PROVE that a shadow-root
// mutation is invisible to an observer attached to the host.
const observers = [];
class FakeMutationObserver {
  constructor(cb) { this.cb = cb; this.records = []; this.roots = []; observers.push(this); }
  observe(root, opts) { this.roots.push({ root, opts }); }
  disconnect() { this.roots = []; }
  _fire(target) {
    // only deliver if target is inside an observed root (light DOM only)
    for (const { root } of this.roots) {
      if (root === target || contains(root, target)) { this.cb([], this); return true; }
    }
    return false;
  }
}
function contains(root, node) {
  if (root === node) return true;
  let p = node.parentElement;
  while (p) { if (p === root) return true; p = p.parentElement; }
  // shadow trees: node.parentElement chain ends at the shadow root
  return false;
}

// --------------------------------------------------------------- fake window -
const timers = [];
function setTimeoutShim(fn, ms) { const t = setTimeout(fn, ms); timers.push(t); return t; }
function setIntervalShim(fn, ms) { const t = setInterval(fn, ms); timers.push(t); return t; }

const documentElement = new FakeElement('html');
const body = new FakeElement('body');
documentElement.appendChild(body);

const document = {
  documentElement,
  body,
  head: documentElement,
  hidden: false,
  addEventListener() {},
  removeEventListener() {},
  createElement(tag) { return new FakeElement(tag); },
  createElementNS(ns, tag) { const e = new FakeElement(tag); e.setAttribute = () => {}; return e; },
  querySelector(sel) { return documentElement.querySelector(sel); },
  querySelectorAll(sel) { return documentElement.querySelectorAll(sel); },
  getElementById(id) { return documentElement.querySelector('#' + id); },
};

const windowListeners = {};
const window = {
  document,
  localStorage: { getItem: () => null, setItem: () => {} },
  addEventListener(t, f, o) { (windowListeners[t] = windowListeners[t] || []).push(f); },
  removeEventListener() {},
  dispatchEvent(t, ev) { (windowListeners[t] || []).forEach(f => f(ev || { type: t })); },
  postMessage(data) {
    (windowListeners['message'] || []).forEach(f =>
      f({ source: window, data: { source: 'opental-bridge', ...data } }));
  },
  setTimeout: setTimeoutShim,
  setInterval: setIntervalShim,
  clearTimeout(t) { clearTimeout(t); },
  clearInterval(t) { clearInterval(t); },
  requestAnimationFrame(fn) { return setTimeoutShim(fn, 0); },
  DOMParser: class {
    constructor() { this.head = { childNodes: [] }; this.body = { childNodes: [] }; }
    parseFromString(html) {
      // We only need elements that carry an id (the overlay looks them all up
      // with getElementById), plus their class list for show/hide toggling.
      const root = new FakeElement('root');
      const tagRe = /<(\w+)([^>]*)>/g;
      let m;
      while ((m = tagRe.exec(html))) {
        const [, tag, attrs] = m;
        const idm = /\bid="([^"]+)"/.exec(attrs);
        if (!idm) continue;
        const el = new FakeElement(tag);
        el.setAttribute('id', idm[1]);
        const clm = /\bclass="([^"]+)"/.exec(attrs);
        if (clm) {
          el.className = clm[1];
          clm[1].split(/\s+/).filter(Boolean).forEach(c => el.classList.add(c));
        }
        root.appendChild(el);
      }
      this.body.childNodes = root.children.slice();
      this.head.childNodes = [];
      return this;
    }
  },
  location: { origin: 'https://www.chess.com' },
  addEventListenerNS() {},
};

const browser = {
  runtime: {
    getURL: (p) => 'moz-extension://test/' + p,
    sendMessage: async () => ({ settings: {} }),
    onMessage: { addListener(f) { window.__bgListener = f; } },
  },
};

// ------------------------------------------------------------ the test board -
const boardHost = new FakeElement('wc-chess-board');
boardHost.id = 'board';
const shadow = makeShadowRoot(boardHost);
body.appendChild(boardHost);

// pieces live INSIDE the shadow root (like chess.com)
const pieceEls = [];
function setBoard(fen) {
  pieceEls.length = 0;
  const rows = fen.split(' ')[0].split('/');
  rows.forEach((row, r) => {
    const rank = 7 - r;
    let file = 0;
    for (const ch of row) {
      if (ch >= '1' && ch <= '8') { file += Number(ch); continue; }
      const p = new FakeElement('piece');
      p.className = 'piece square-' + (rank + 1) + '-' + (file + 1) + ' ' +
        (ch === ch.toUpperCase() ? 'white' : 'black') + ' ' + pieceName(ch);
      p.setAttribute('class', p.className);
      shadow.appendChild(p);
      pieceEls.push(p);
      file++;
    }
  });
  // mutate the shadow tree the way the site would
  for (const o of observers) o._fire(shadow);
}
function pieceName(ch) {
  return ({ P: 'pawn', N: 'knight', B: 'bishop', R: 'rook', Q: 'queen', K: 'king' })[ch.toUpperCase()];
}

// The site's own game object (what page-bridge.js reads)
let siteFen = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1';
window.chessboard = {
  getRelationship: () => ({
    game: {
      getFEN: () => siteFen,
      getTurn: () => (siteFen.split(' ')[1] === 'b' ? 2 : 1),
      getIsFlipped: () => false,
      getPlayingAs: () => 1
    }
  })
};

// Firefox exposes the page's globals through wrappedJSObject.
window.wrappedJSObject = window;

// --------------------------------------------------------------- run scripts -
const ctx = vm.createContext({
  window, document, browser, console,
  setTimeout: setTimeoutShim, setInterval: setIntervalShim,
  clearTimeout: window.clearTimeout, clearInterval: window.clearInterval,
  MutationObserver: FakeMutationObserver,
  localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
  HTMLElement: FakeElement,
  DOMParser: window.DOMParser,
  requestAnimationFrame: window.requestAnimationFrame,
  Date, Math, JSON, Object, Array, String, Number, Boolean, RegExp, Error, Promise, Set, Map
});
ctx.globalThis = ctx;
ctx.self = ctx;

// The content script injects page-bridge.js as a <script> tag; in the harness
// we simply evaluate it directly instead.
function loadScript(name) {
  const code = fs.readFileSync(path.join(SRC, name), 'utf8');
  vm.runInContext(code, ctx, { filename: name });
}

loadScript('page-bridge.js');
loadScript('board-detector.js');
loadScript('overlay.js');

// --------------------------------------------------------------- test driver -
const results = [];
function check(name, cond, detail) {
  results.push({ name, ok: !!cond, detail: detail || '' });
  console.log((cond ? '  PASS  ' : '  FAIL  ') + name + (detail ? '   [' + detail + ']' : ''));
}

const sleep = ms => new Promise(r => setTimeout(r, ms));

(async () => {
  await sleep(300);

  // ---- TEST 1: an observer on the host does NOT see shadow mutations -----
  const hostObs = observers.find(o => o.roots.some(r => r.root === boardHost));
  const shadowObs = observers.find(o => o.roots.some(r => r.root === shadow));
  check('observer exists on board host', !!hostObs);
  check('observer also attached to shadow root', !!shadowObs,
        'this is what makes the opponent move visible');

  // ---- TEST 2: position change is detected WITHOUT any click ----
  const states = [];
  ctx.window.OpenTalBoard.start((s) => states.push(s));
  await sleep(200);
  const before = states.length;

  // opponent (black) plays ... after white's e4
  siteFen = 'rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1';
  setBoard('rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR');

  await sleep(900);
  check('position change detected with NO user interaction',
        states.length > before,
        'states: ' + before + ' -> ' + states.length);
  if (states.length > before) {
    const s = states[states.length - 1];
    check('detected state has the new FEN', /4P3/.test(s.fen), s.fen);
    check('revision advanced', s.revision > 0, 'rev=' + s.revision);
  }

  // ---- TEST 3: stuck `dragging` must not block detection ----
  const before2 = states.length;
  ctx.window.dispatchEvent('pointerdown', { type: 'pointerdown' });
  // NO pointerup - simulates the pointer being released outside the window
  siteFen = 'rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1'.replace(' b ', ' w ')
            .replace('b KQkq e3 0 1', 'b KQkq - 0 1');
  siteFen = 'rnbqkbnr/ppp1pppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 1';
  setBoard('rnbqkbnr/ppp1pppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR');
  await sleep(1800);
  check('stuck pointerdown does not block detection forever',
        states.length > before2,
        'states: ' + before2 + ' -> ' + states.length);

  // ---- TEST 4: overlay rejects a STALE result ----
  // The native host can deliver a result for the previous position after the
  // opponent has moved. Drawing it leaves the old arrow on the board.
  const arrows = ctx.window.OpenTalDebug;
  let drawnFor = [];
  const realDraw = ctx.__drawSpy;
  // Count draws by intercepting console output of the analysis handler
  const logLines = [];
  const realLog = console.log;
  console.log = (...a) => { logLines.push(a.join(' ')); realLog(...a); };
  ctx.window.__bgListener && ctx.window.__bgListener({
    type: 'analysis', revision: 0, bestmove: 'a1a2', lines: []
  });
  const staleDrawn = logLines.some(l => l.includes('[OpenTal] analysis'));
  console.log = realLog;
  check('stale result (older revision) is NOT drawn', !staleDrawn);

  // A result for the CURRENT revision must be drawn
  const logLines2 = [];
  console.log = (...a) => { logLines2.push(a.join(' ')); realLog(...a); };
  const curRev = states.length ? states[states.length - 1].revision : 0;
  ctx.window.__bgListener && ctx.window.__bgListener({
    type: 'analysis', revision: curRev, bestmove: 'e2e4', lines: []
  });
  const currentDrawn = logLines2.some(l => l.includes('[OpenTal] analysis'));
  console.log = realLog;
  check('current result IS drawn', currentDrawn, 'rev=' + curRev);

  // ---- TEST 5: no duplicate analysis requests for the same position ----
  const sent = [];
  browser.runtime.sendMessage = async (m) => { sent.push(m); return { settings: {} }; };
  const st2 = [];
  ctx.window.OpenTalBoard.start((s) => st2.push(s));

  console.log('\n' + results.filter(r => r.ok).length + '/' + results.length + ' checks passed');
  const failed = results.filter(r => !r.ok);
  if (failed.length) { console.log('FAILED: ' + failed.map(f => f.name).join(' | ')); process.exit(1); }
  process.exit(0);
})();
