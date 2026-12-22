/* Relays analysis requests between Chess.com tabs and the OpenTal native host. */

const HOST_NAME = 'com.opental.analysis';
const DEFAULT_SETTINGS = {
  searchMode: 'time',
  movetime: 250,
  depth: 12,
  hash: 128,
  threads: 1,
  multiPv: 1,
  useBook: true,
  talMode: true,
  talRandom: false,
  ponder: true,
  style: 'tal',
  humanStrength: 70,
  trollTalk: true
};

const pending = new Map();
const queue = [];
let port = null;
let ready = false;
let engineName = null;
let nextId = 0;
let settings = Object.assign({}, DEFAULT_SETTINGS);
let reconnectTimer = null;
let pingTimer = null;
let lastPong = 0;
let lastError = null;

function report(message) {
  console.log('[OpenTal background]', message);
}

function deliverPendingError(message) {
  for (const [id, request] of pending) {
    pending.delete(id);
    browser.tabs.sendMessage(request.tabId, {
      type: 'error',
      id,
      message
    }).catch(() => {});
  }
}

function scheduleReconnect(delay) {
  if (reconnectTimer) return;
  reconnectTimer = setTimeout(() => {
    reconnectTimer = null;
    connect();
  }, delay || 3000);
}

function stopPing() {
  if (pingTimer) clearInterval(pingTimer);
  pingTimer = null;
}

function disconnectPort(message) {
  const oldPort = port;
  port = null;
  ready = false;
  engineName = null;
  stopPing();
  if (message) {
    lastError = message;
    deliverPendingError(message);
  }
  // Pending requests were failed above; do not replay their stale positions
  // after reconnect. The overlay will retry against the current board state.
  queue.length = 0;
  if (oldPort) {
    try { oldPort.disconnect(); } catch (error) { /* already gone */ }
  }
  scheduleReconnect(3000);
}

function sanitizeSettings(input) {
  const source = input && typeof input === 'object' ? input : {};
  const clamp = (value, min, max, fallback) => {
    const number = Number(value);
    if (!Number.isFinite(number)) return fallback;
    return Math.max(min, Math.min(max, Math.round(number)));
  };
  const bool = (value, fallback) => typeof value === 'boolean' ? value : fallback;
  const mode = source.searchMode === 'depth' ? 'depth' : 'time';
  const validStyles = ['tal', 'morphy', 'capablanca', 'fischer', 'petrosian', 'nimzowitsch', 'human', 'troll'];
  return {
    searchMode: mode,
    movetime: clamp(source.movetime, 50, 10000, DEFAULT_SETTINGS.movetime),
    depth: clamp(source.depth, 1, 30, DEFAULT_SETTINGS.depth),
    hash: clamp(source.hash, 1, 4096, DEFAULT_SETTINGS.hash),
    threads: clamp(source.threads, 1, 8, DEFAULT_SETTINGS.threads),
    multiPv: clamp(source.multiPv, 1, 3, DEFAULT_SETTINGS.multiPv),
    lineOpacity1: clamp(source.lineOpacity1, 0, 100, 100),
    lineOpacity2: clamp(source.lineOpacity2, 0, 100, 80),
    lineOpacity3: clamp(source.lineOpacity3, 0, 100, 80),
    useBook: bool(source.useBook, DEFAULT_SETTINGS.useBook),
    talMode: bool(source.talMode, DEFAULT_SETTINGS.talMode),
    talRandom: bool(source.talRandom, DEFAULT_SETTINGS.talRandom),
    ponder: bool(source.ponder, DEFAULT_SETTINGS.ponder),
    style: validStyles.includes(source.style) ? source.style : DEFAULT_SETTINGS.style,
    humanStrength: clamp(source.humanStrength, 0, 100, 70),
    trollTalk: bool(source.trollTalk, DEFAULT_SETTINGS.trollTalk)
  };
}

function toUciOptions(current) {
  const isTal = current.style === 'tal';
  return {
    Hash: current.hash,
    Threads: current.threads,
    MultiPV: current.multiPv,
    UseBook: current.useBook,
    // Tal-only switches are meaningless for the other personalities, and
    // Tal randomness would make a positional style play random moves.
    TalMode: isTal ? current.talMode : true,
    TalRandom: isTal ? current.talRandom : false,
    Ponder: current.ponder,
    Style: current.style,
    HumanStrength: current.humanStrength,
    // The engine only taunts under Style=troll; send the switch regardless.
    TrollTalk: current.trollTalk
  };
}

async function loadSettings() {
  try {
    const stored = await browser.storage.local.get('opentalSettings');
    settings = sanitizeSettings(stored.opentalSettings);
  } catch (error) {
    settings = Object.assign({}, DEFAULT_SETTINGS);
  }
  return settings;
}

function sendConfigure() {
  // Configuration changes the host search generation, cancelling every search
  // queued before it. Coalesce duplicate configurations and put the newest one
  // first so queued analyses always run with the latest settings.
  for (let i = queue.length - 1; i >= 0; i--) {
    if (queue[i].type === 'configure') queue.splice(i, 1);
  }
  queue.unshift({
    type: 'configure',
    searchMode: settings.searchMode,
    movetime: settings.movetime,
    depth: settings.depth,
    options: toUciOptions(settings)
  });
  flush();
}

function deliver(msg) {
  const request = pending.get(msg.id);
  if (!request) return;
  pending.delete(msg.id);
  const out = Object.assign({}, msg, { revision: request.revision });
  browser.tabs.sendMessage(request.tabId, out).catch(() => {});
}

function flush() {
  while (ready && queue.length && port) {
    try {
      port.postMessage(queue.shift());
    } catch (error) {
      report('native host write failed: ' + error);
      disconnectPort('OpenTal native host write failed: ' + error);
      return;
    }
  }
}

function connect() {
  if (port) return;
  if (reconnectTimer) {
    clearTimeout(reconnectTimer);
    reconnectTimer = null;
  }

  let newPort;
  try {
    newPort = browser.runtime.connectNative(HOST_NAME);
  } catch (error) {
    report('native host unavailable: ' + error);
    lastError = 'OpenTal native host unavailable: ' + error + '. From firefox-extension/, run python3 native-host/install-native-host.py --install then --check.';
    scheduleReconnect(3000);
    return;
  }
  port = newPort;

  port.onMessage.addListener((msg) => {
    if (msg.type === 'ready') {
      ready = true;
      lastError = null;
      lastPong = Date.now();
      engineName = msg.engine;
      report('connected to ' + engineName);
      sendConfigure();
      flush();
      stopPing();
      pingTimer = setInterval(() => {
        if (!ready || !port) return;
        if (Date.now() - lastPong > 15000) {
          report('native host ping timeout');
          disconnectPort('OpenTal native host stopped responding');
          return;
        }
        try {
          port.postMessage({ type: 'ping' });
        } catch (error) {
          disconnectPort('OpenTal native host write failed: ' + error);
        }
      }, 5000);
    } else if (msg.type === 'fatal' || (msg.type === 'error' && msg.id == null)) {
      report('native host fatal: ' + msg.message);
      disconnectPort(msg.message || 'OpenTal native host failed to start');
    } else if (msg.type === 'analysis' || msg.type === 'error') {
      report('host -> tab ' + JSON.stringify(msg).slice(0, 300));
      deliver(msg);
    } else if (msg.type === 'configured') {
      report('settings applied');
    } else if (msg.type === 'pong') {
      lastPong = Date.now();
      engineName = msg.engine || engineName;
    }
  });

  port.onDisconnect.addListener(() => {
    if (port !== newPort) return;
    const error = newPort.error ? String(newPort.error.message || newPort.error) : '';
    disconnectPort(
      error || 'OpenTal native host disconnected. From firefox-extension/, run python3 native-host/install-native-host.py --install then --check, then reload the add-on.'
    );
  });
}



browser.runtime.onMessage.addListener((msg, sender) => {
  if (msg.type === 'analyse') {
    if (!sender.tab) return Promise.resolve({ ok: false });
    const id = ++nextId;
    const tabId = sender.tab.id;

    // A new request supersedes the previous one for the same tab: the engine
    // can only work on one position at a time. Clear both queued and in-flight
    // entries so a stale result can never be drawn over the new board.
    // Superseding is normal operation (the user moved), so do NOT surface it
    // as an error - just drop the stale request silently.
    for (const [oldId, request] of pending) {
      if (request.tabId === tabId) {
        pending.delete(oldId);
      }
    }
    for (let i = queue.length - 1; i >= 0; i--) {
      if (queue[i].type === 'analyse' && queue[i].tabId === tabId) {
        queue.splice(i, 1);
      }
    }
    pending.set(id, { tabId, revision: msg.revision });

    queue.push({
      type: 'analyse',
      id,
      tabId,
      fen: msg.fen,
      moves: msg.moves || [],
      searchMode: msg.searchMode || settings.searchMode,
      movetime: msg.movetime || settings.movetime,
      depth: msg.depth || settings.depth,
      style: msg.style || settings.style
    });
    flush();
    return Promise.resolve({ ok: true, id });
  }
  if (msg.type === 'trollEvent') {
    // Page/game-state events from the content script (puzzle vs game, the
    // human's colour, the site's official result). Relay to the host, which
    // forwards them to the engine's troll command channel. Validated here and
    // again in the host - a bad value must never reach the engine.
    const allowed = {
      context: ['puzzle', 'game', 'unknown'],
      gameover: ['w', 'b', 'draw'],
      player: ['w', 'b', 'none']
    }[msg.event];
    if (!allowed || allowed.indexOf(msg.value) === -1) {
      return Promise.resolve({ ok: false, error: 'invalid trollEvent' });
    }
    queue.push({ type: 'trollEvent', event: msg.event, value: msg.value });
    flush();
    return Promise.resolve({ ok: true });
  }
  if (msg.type === 'status') {
    return Promise.resolve({ ready, engine: engineName, settings, lastError });
  }
  if (msg.type === 'getSettings') {
    return Promise.resolve({ settings, ready, engine: engineName, lastError });
  }
  if (msg.type === 'saveSettings') {
    settings = sanitizeSettings(msg.settings);
    return browser.storage.local.set({ opentalSettings: settings }).then(() => {
      sendConfigure();
      return { ok: true, settings, ready, engine: engineName };
    });
  }
  return Promise.resolve({ ok: false });
});

loadSettings().then(connect);
