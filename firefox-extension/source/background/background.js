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
  style: 'tal'
};

const pending = new Map();
const queue = [];
let port = null;
let ready = false;
let engineName = null;
let nextId = 0;
let settings = Object.assign({}, DEFAULT_SETTINGS);

function report(message) {
  console.log('[OpenTal background]', message);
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
  const validStyles = ['tal', 'morphy', 'capablanca', 'fischer', 'petrosian'];
  return {
    searchMode: mode,
    movetime: clamp(source.movetime, 50, 10000, DEFAULT_SETTINGS.movetime),
    depth: clamp(source.depth, 1, 30, DEFAULT_SETTINGS.depth),
    hash: clamp(source.hash, 1, 4096, DEFAULT_SETTINGS.hash),
    threads: clamp(source.threads, 1, 8, DEFAULT_SETTINGS.threads),
    multiPv: clamp(source.multiPv, 1, 3, DEFAULT_SETTINGS.multiPv),
    useBook: bool(source.useBook, DEFAULT_SETTINGS.useBook),
    talMode: bool(source.talMode, DEFAULT_SETTINGS.talMode),
    talRandom: bool(source.talRandom, DEFAULT_SETTINGS.talRandom),
    ponder: bool(source.ponder, DEFAULT_SETTINGS.ponder),
    style: validStyles.includes(source.style) ? source.style : DEFAULT_SETTINGS.style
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
    Style: current.style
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
  queue.push({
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
  while (ready && queue.length) {
    port.postMessage(queue.shift());
  }
}

function connect() {
  try {
    port = browser.runtime.connectNative(HOST_NAME);
  } catch (error) {
    report('native host unavailable: ' + error);
    setTimeout(connect, 3000);
    return;
  }

  port.onMessage.addListener((msg) => {
    if (msg.type === 'ready') {
      ready = true;
      engineName = msg.engine;
      report('connected to ' + engineName);
      sendConfigure();
      flush();
    } else if (msg.type === 'analysis' || msg.type === 'error') {
      report('host -> tab ' + JSON.stringify(msg).slice(0, 300));
      deliver(msg);
    } else if (msg.type === 'configured') {
      report('settings applied');
    } else if (msg.type === 'pong') {
      engineName = msg.engine;
    }
  });

  port.onDisconnect.addListener(() => {
    ready = false;
    port = null;
    for (const id of pending.keys()) {
      deliver({ type: 'error', id, message: 'OpenTal native host disconnected' });
    }
    setTimeout(connect, 3000);
  });
}



browser.runtime.onMessage.addListener((msg, sender) => {
  if (msg.type === 'analyse') {
    const id = ++nextId;
    const tabId = sender.tab.id;
    pending.set(id, { tabId, revision: msg.revision });

    // A new request supersedes the previous one for the same tab: the engine
    // can only work on one position at a time, so anything still queued for
    // this tab is now pointless. Drop it instead of letting the queue grow
    // and starve the current search.
    for (let i = queue.length - 1; i >= 0; i--) {
      if (queue[i].type === 'analyse' && queue[i].tabId === tabId) {
        pending.delete(queue[i].id);
        queue.splice(i, 1);
      }
    }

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
  if (msg.type === 'status') {
    return Promise.resolve({ ready, engine: engineName, settings });
  }
  if (msg.type === 'getSettings') {
    return Promise.resolve({ settings, ready, engine: engineName });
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
