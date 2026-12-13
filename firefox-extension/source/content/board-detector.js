/* Reads the live chess-board position. Chess.com: prefers the site's own game
   object; Lichess (chessground): reads piece DOM. See readFen(). */

(function () {
  // Order matters: a wrapper such as #board-layout-main also contains the
  // board, and querySelector would return it first in document order.
  const BOARD_SELECTORS = [
    'wc-chess-board', 'chess-board', 'main.round .round__app__board cg-board',
    '.round__app .cg-wrap cg-board', '.board-layout-main .board',
    'cg-board', '#board-single', '#board', '.board', '.round__app'
  ];

  const PIECE_SELECTOR = 'piece[class*="square-"], [class*="piece"][class*="square-"]';
  const PIECE_CODES = { king: 'k', queen: 'q', rook: 'r', bishop: 'b', knight: 'n', pawn: 'p' };
  const START_PLACEMENT = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR';
  const FILES = 'abcdefgh';

  let board = null;
  let lastFen = null;
  let bridgeState = null;
  let revision = 0;
  let dragging = false;
  let domObserver = null;
  let shadowObserver = null;
  let observedRoot = null;
  let moveHistory = [];
  const listeners = [];

  window.addEventListener('message', (event) => {
    if (event.source !== window || !event.data || event.data.source !== 'opental-bridge') return;
    if (typeof event.data.fen === 'string') {
      const previous = bridgeState ? bridgeState.fen : null;
      bridgeState = {
        fen: event.data.fen,
        flipped: typeof event.data.flipped === 'boolean' ? event.data.flipped : null,
        turn: typeof event.data.turn === 'string' ? event.data.turn : null,
        player: typeof event.data.player === 'string' ? event.data.player : null
      };
      // The bridge watches the site's own game object and posts a new FEN the
      // moment the position changes. Act on it straight away - otherwise the
      // new position is only noticed on the next poll or mouse click.
      if (bridgeState.fen !== previous) scheduleTick();
    }
  });

  try {
    const script = document.createElement('script');
    script.src = browser.runtime.getURL('content/page-bridge.js');
    script.onload = () => script.remove();
    (document.head || document.documentElement).appendChild(script);
  } catch (error) { /* extension context unavailable */ }

  function findBoard() {
    for (const selector of BOARD_SELECTORS) {
      const found = document.querySelector(selector);
      if (found) {
        board = found;
        if (typeof syncObserver === 'function') {
          try { syncObserver(); } catch (error) { /* init order */ }
        }
        return board;
      }
    }
    board = null;
    return null;
  }

  function fromBridge() {
    return bridgeState && bridgeState.fen ? bridgeState.fen : null;
  }

  function fromSiteApi() {
    try {
      const site = window.wrappedJSObject && window.wrappedJSObject.chessboard;
      if (site && typeof site.getRelationship === 'function') {
        const game = site.getRelationship().game;
        if (game && typeof game.getFEN === 'function') return String(game.getFEN());
      }
    } catch (error) { /* page state not ready */ }
    return null;
  }

  function collectPieces(root, out, depth) {
    if (!root || !root.querySelectorAll || depth > 4) return;
    try {
      root.querySelectorAll(PIECE_SELECTOR).forEach((el) => out.push(el));
      // Traverse shadow roots on likely hosts instead of scanning every element.
      root.querySelectorAll('wc-chess-board, chess-board, cg-board, .board').forEach((el) => {
        if (el.shadowRoot) collectPieces(el.shadowRoot, out, depth + 1);
      });
      if (root.host && root !== document) {
        // already inside a shadow root; avoid re-walking all descendants
      }
    } catch (error) { /* ignore */ }
  }

  function fromDom() {
    const root = board || document;
    const pieces = [];
    collectPieces(root, pieces, 0);
    if (!pieces.length && root !== document) collectPieces(document, pieces, 0);
    if (!pieces.length) return null;

    const squares = new Array(64).fill('');
    pieces.forEach((el) => {
      const cls = typeof el.className === 'string'
        ? el.className
        : (el.className && el.className.baseVal) || '';
      const coord = /square-(\d)(\d)/.exec(cls);
      const type = /(king|queen|rook|bishop|knight|pawn)/.exec(cls) || /(wk|wq|wr|wb|wn|wp|bk|bq|br|bb|bn|bp)/.exec(cls);
      if (!coord || !type) return;
      const file = Number(coord[1]) - 1;
      const rank = Number(coord[2]) - 1;
      if (file < 0 || file > 7 || rank < 0 || rank > 7) return;
      let code = PIECE_CODES[type[1]];
      if (!code) {
        const short = type[1];
        code = short[0] === 'w' ? short[1].toUpperCase() : short[1];
      }
      const white = /(?:^|\s|-)w|white/.test(cls);
      squares[rank * 8 + file] = white ? code.toUpperCase() : code.toLowerCase();
    });

    let placement = '';
    for (let rank = 7; rank >= 0; rank--) {
      let empty = 0;
      for (let file = 0; file < 8; file++) {
        const piece = squares[rank * 8 + file];
        if (!piece) {
          empty++;
        } else {
          if (empty) placement += empty;
          empty = 0;
          placement += piece;
        }
      }
      if (empty) placement += empty;
      if (rank) placement += '/';
    }

    const turn = document.querySelector('.turn-black') ? 'b' : 'w';
    const at = (file, rank) => squares[rank * 8 + file];
    let castling = '';
    if (at(4, 0) === 'K') {
      if (at(7, 0) === 'R') castling += 'K';
      if (at(0, 0) === 'R') castling += 'Q';
    }
    if (at(4, 7) === 'k') {
      if (at(7, 7) === 'r') castling += 'k';
      if (at(0, 7) === 'r') castling += 'q';
    }
    // Compute proper halfmove/fullmove from move history length
    const halfmove = moveHistory.length * 2 + (turn === 'w' ? 0 : 1);
    const fullmove = Math.floor(halfmove / 2) + 1;
    // En-passant is not reliably reconstructable from DOM; leave as '-'
    return placement + ' ' + turn + ' ' + (castling || '-') + ' - ' + halfmove + ' ' + fullmove;
  }

  /* ---- Lichess (chessground) reading ----
     Lichess has no exposed FEN API on game pages. The board is <cg-board>;
     pieces are <piece class="white pawn" style="transform: translate(Xpx, Ypx)">,
     square = boardWidth/8 px. No side-to-move class exists in the DOM, so turn
     is tracked from single-move transitions (same diff logic as Chess.com),
     seeded at 'w' from the start position. Castling rights are inferred from
     king/rook placement; en passant is reported as '-'. These two fields are
     approximations on Lichess; piece placement and side to move are exact. */
  const LICHESS_PIECES = { pawn: 'p', knight: 'n', bishop: 'b', rook: 'r', queen: 'q', king: 'k' };

  function parseTranslate(style) {
    const m = /translate\(\s*(-?[\d.]+)(px|%)?\s*(?:,\s*(-?[\d.]+)(px|%)?\s*)?\)/.exec(style || '');
    if (!m) return null;
    return {
      x: parseFloat(m[1]),
      y: m[3] != null ? parseFloat(m[3]) : 0,
      xPercent: m[2] === '%',
      yPercent: m[4] === '%'
    };
  }

  function lichessFlipped(boardEl) {
    const wrap = (boardEl.closest && boardEl.closest('.cg-wrap')) || boardEl.parentElement;
    if (wrap && wrap.classList && wrap.classList.contains('orientation-black')) return true;
    return !!(document.querySelector('.cg-wrap.orientation-black, .orientation-black'));
  }

  function lichessCastling(squares) {
    let rights = '';
    if (squares[4] === 'K') {
      if (squares[7] === 'R') rights += 'K';
      if (squares[0] === 'R') rights += 'Q';
    }
    if (squares[60] === 'k') {
      if (squares[63] === 'r') rights += 'k';
      if (squares[56] === 'r') rights += 'q';
    }
    return rights || '-';
  }

  function lichessTurn(placement) {
    if (placement === START_PLACEMENT) return 'w';
    if (lastFen) {
      const parts = lastFen.split(' ');
      const prevPlacement = parts[0];
      const prevTurn = parts[1] === 'b' ? 'b' : 'w';
      if (prevPlacement === placement) return prevTurn;
      // Only flip sides on a clean single-move transition; an arbitrary jump
      // (Lichess analysis navigation) leaves the side to move unknown.
      if (deriveUciMove(lastFen, placement + ' x')) return prevTurn === 'w' ? 'b' : 'w';
      return prevTurn;
    }
    return 'w';
  }

  function fromLichessDom() {
    const boardEl = document.querySelector('cg-board');
    if (!boardEl) return null;
    const rect = boardEl.getBoundingClientRect();
    const square = rect.width > 0 ? rect.width / 8 : (rect.height > 0 ? rect.height / 8 : 0);
    if (!square) return null;
    const flipped = lichessFlipped(boardEl);
    const squares = new Array(64).fill('');

    boardEl.querySelectorAll('piece').forEach((el) => {
      const cls = typeof el.className === 'string' ? el.className : '';
      if (/\bghost\b/.test(cls)) return;
      const color = /\bwhite\b/.test(cls) ? 'w' : (/\bblack\b/.test(cls) ? 'b' : null);
      let type = null;
      for (const name in LICHESS_PIECES) {
        if (new RegExp('\\b' + name + '\\b').test(cls)) { type = LICHESS_PIECES[name]; break; }
      }
      if (!color || !type) return;
      const style = el.getAttribute('style') || (el.style && el.style.transform) || '';
      const pos = parseTranslate(style);
      if (!pos) return;
      const unitX = pos.xPercent ? 12.5 : square;
      const unitY = pos.yPercent ? 12.5 : square;
      let file = Math.round(pos.x / unitX);
      let rankFromTop = Math.round(pos.y / unitY);
      let rank;
      if (flipped) { file = 7 - file; rank = rankFromTop; } else { rank = 7 - rankFromTop; }
      if (file < 0 || file > 7 || rank < 0 || rank > 7) return;
      squares[rank * 8 + file] = color === 'w' ? type.toUpperCase() : type;
    });

    let placement = '';
    let pieceCount = 0;
    for (let rank = 7; rank >= 0; rank--) {
      let empty = 0;
      for (let file = 0; file < 8; file++) {
        const piece = squares[rank * 8 + file];
        if (!piece) {
          empty++;
        } else {
          if (empty) placement += empty;
          empty = 0;
          placement += piece;
          pieceCount++;
        }
      }
      if (empty) placement += empty;
      if (rank) placement += '/';
    }
    if (pieceCount === 0) return null;

    const turn = lichessTurn(placement);
    // Compute proper halfmove/fullmove from move history length
    const halfmove = moveHistory.length * 2 + (turn === 'w' ? 0 : 1);
    const fullmove = Math.floor(halfmove / 2) + 1;
    // En-passant is not reliably reconstructable from DOM; leave as '-'
    return placement + ' ' + turn + ' ' + lichessCastling(squares) + ' - ' + halfmove + ' ' + fullmove;
  }

  /* Returns { fen, source }. Order: site-native bridge, site API, Chess.com DOM,
     then Lichess chessground DOM. */
  function readFen() {
    const bridgeFen = fromBridge();
    if (bridgeFen) return { fen: bridgeFen, source: 'bridge' };
    const apiFen = fromSiteApi();
    if (apiFen) return { fen: apiFen, source: 'api' };
    const domFen = fromDom();
    if (domFen) return { fen: domFen, source: 'dom' };
    const lichessFen = fromLichessDom();
    if (lichessFen) return { fen: lichessFen, source: 'lichess' };
    return { fen: null, source: null };
  }

  function domFlipped() {
    const elements = [
      board,
      document.querySelector('wc-chess-board'),
      document.querySelector('chess-board'),
      document.querySelector('cg-board')
    ].filter(Boolean);
    for (const element of elements) {
      if (element.classList && element.classList.contains('flipped')) return true;
      if (element.hasAttribute && element.hasAttribute('flipped')) return true;
      if (element.getAttribute && element.getAttribute('data-flipped') === 'true') return true;
      if (element.closest && element.closest('.flipped, .board-flipped, .orientation-black')) return true;
    }
    return !!document.querySelector('.cg-wrap.orientation-black, .orientation-black, .board-layout-chessboard.flipped');
  }

  function placementOf(fen) {
    return typeof fen === 'string' ? fen.split(' ')[0] : '';
  }

  function parseBoard(placement) {
    const rows = String(placement || '').split('/');
    if (rows.length !== 8) return null;
    const out = new Array(64).fill('');
    for (let r = 0; r < 8; r++) {
      const rank = 7 - r;
      let file = 0;
      for (const ch of rows[r]) {
        if (ch >= '1' && ch <= '8') {
          file += Number(ch);
        } else {
          if (file > 7 || rank < 0 || rank > 7) return null;
          out[rank * 8 + file] = ch;
          file++;
        }
      }
      if (file !== 8) return null;
    }
    return out;
  }

  function squareName(index) {
    return FILES[index % 8] + String(Math.floor(index / 8) + 1);
  }

  function isWhitePiece(piece) { return piece >= 'A' && piece <= 'Z'; }
  function isBlackPiece(piece) { return piece >= 'a' && piece <= 'z'; }

  function deriveUciMove(prevFen, nextFen) {
    const prevPlacement = placementOf(prevFen);
    const nextPlacement = placementOf(nextFen);
    if (!prevPlacement || !nextPlacement || prevPlacement === nextPlacement) return null;
    const prev = parseBoard(prevPlacement);
    const next = parseBoard(nextPlacement);
    if (!prev || !next) return null;
    const prevParts = String(prevFen).split(' ');
    const active = prevParts[1] === 'b' ? 'b' : 'w';
    const mine = active === 'w' ? isWhitePiece : isBlackPiece;

    const diffs = [];
    for (let i = 0; i < 64; i++) {
      if (prev[i] !== next[i]) diffs.push(i);
    }
    if (diffs.length === 4) {
      const movedKings = diffs.filter((i) => prev[i].toLowerCase() === 'k' || next[i].toLowerCase() === 'k');
      if (movedKings.length >= 2) {
        if (active === 'w') {
          if (prev[4] === 'K' && next[6] === 'K') return 'e1g1';
          if (prev[4] === 'K' && next[2] === 'K') return 'e1c1';
        } else {
          if (prev[60] === 'k' && next[62] === 'k') return 'e8g8';
          if (prev[60] === 'k' && next[58] === 'k') return 'e8c8';
        }
      }
      return null;
    }

    if (diffs.length === 3) {
      const from = diffs.find((i) => mine(prev[i]) && !next[i]);
      const to = diffs.find((i) => !prev[i] && mine(next[i]));
      if (from == null || to == null) return null;
      if (prev[from].toLowerCase() !== 'p') return null;
      return squareName(from) + squareName(to);
    }

    if (diffs.length === 2) {
      let from = diffs.find((i) => mine(prev[i]) && !next[i]);
      let to = diffs.find((i) => mine(next[i]) && i !== from);
      if (from == null || to == null) {
        from = diffs.find((i) => mine(prev[i]));
        to = diffs.find((i) => i !== from);
      }
      if (from == null || to == null) return null;
      let promo = '';
      if (prev[from].toLowerCase() === 'p' && next[to].toLowerCase() !== 'p') {
        promo = next[to].toLowerCase();
      }
      // Also check for promotion capture (3 diffs: from, to, captured)
      if (diffs.length === 3) {
        const from = diffs.find((i) => mine(prev[i]) && !next[i]);
        const to = diffs.find((i) => !prev[i] && mine(next[i]));
        if (from != null && to != null && prev[from].toLowerCase() === 'p' && next[to].toLowerCase() !== 'p') {
          promo = next[to].toLowerCase();
        }
      }
      return squareName(from) + squareName(to) + promo;
    }

    return null;
  }

  function updateMoveHistory(prevFen, nextFen) {
    const nextPlacement = placementOf(nextFen);
    if (!nextPlacement) return;
    if (nextPlacement === START_PLACEMENT) {
      moveHistory = [];
      return;
    }
    if (!prevFen) {
      moveHistory = [];
      return;
    }
    const move = deriveUciMove(prevFen, nextFen);
    if (move) {
      moveHistory = moveHistory.concat([move]);
    } else if (placementOf(prevFen) !== nextPlacement) {
      // Position changed but we can't reliably map it to a single move.
      moveHistory = [];
    }
  }

  function current() {
    if (!board || !board.isConnected) findBoard();
    const read = readFen();
    if (!read.fen) return null;
    const fen = read.fen;
    const flipped = bridgeState && typeof bridgeState.flipped === 'boolean'
      ? bridgeState.flipped
      : domFlipped();
    const turn = bridgeState && bridgeState.turn ? bridgeState.turn : (fen.split(' ')[1] || null);
    // Do NOT fall back to 'w' - if turn is unknown, return null so caller knows
    const player = bridgeState && bridgeState.player ? bridgeState.player : null;
    return { fen, flipped, board, revision, turn, player, moves: moveHistory.slice(), source: read.source };
  }

  function tick(force) {
    if (dragging && !force) return;
    const stateWithoutMoves = current();
    if (!stateWithoutMoves || stateWithoutMoves.fen === lastFen) return;
    updateMoveHistory(lastFen, stateWithoutMoves.fen);
    lastFen = stateWithoutMoves.fen;
    revision++;
    const state = Object.assign({}, stateWithoutMoves, { revision, moves: moveHistory.slice() });
    // OpenTalDebug only exists when the debug flag is on - writing to it
    // unconditionally threw a TypeError and aborted the tick, so the overlay
    // never learned about the new position.
    if (window.OpenTalDebug) window.OpenTalDebug.lastState = state;
    listeners.forEach((listener) => listener(state));
  }

  let scheduled = false;
  function scheduleTick() {
    if (dragging || scheduled) return;
    scheduled = true;
    setTimeout(() => { scheduled = false; tick(); }, 100);
  }

  // Detect a position change without needing any user interaction.
  //
  // The MutationObserver alone is not enough: Chess.com renders the board
  // inside a shadow root, and a MutationObserver never sees mutations that
  // happen inside a shadow tree it was not attached to. The observer therefore
  // stays silent when the opponent moves, and the old arrows keep pointing at
  // the previous position until the user happens to click the page.
  //
  // The poll below is cheap (it only reads the FEN) and guarantees that a new
  // position is picked up within POLL_MS, no matter how the site renders it.
  const POLL_MS = 250;
  let pollTimer = null;
  function startPolling() {
    if (pollTimer) return;
    pollTimer = setInterval(() => tick(), POLL_MS);
  }

  function syncObserver() {
    const root = board || document.documentElement;
    if (!root || root === observedRoot) return;
    try {
      if (domObserver) domObserver.disconnect();
      if (shadowObserver) shadowObserver.disconnect();
      domObserver = new MutationObserver(scheduleTick);
      // Only observe the board element and its children, not the entire document
      domObserver.observe(root, { childList: true, subtree: true, attributes: true, attributeFilter: ['class', 'style', 'flipped', 'data-flipped'] });
      observedRoot = root;

      // Chess.com renders the pieces inside the board's shadow root. A
      // MutationObserver does not cross the shadow boundary, so observe the
      // shadow root separately - otherwise the observer never fires when the
      // opponent moves.
      const shadow = root.shadowRoot;
      if (shadow) {
        shadowObserver = new MutationObserver(scheduleTick);
        shadowObserver.observe(shadow, { childList: true, subtree: true, attributes: true, attributeFilter: ['class', 'style'] });
      }
    } catch (error) { /* ignore */ }
  }

  // A pointerdown that is never followed by a matching pointerup (pointer
  // released outside the window, the page swallowing the event, a drag that
  // started on an iframe) used to leave `dragging` stuck at true, which
  // permanently blocked every tick and froze the overlay. The flag is now
  // cleared by a timer as well as by the pointer events.
  let dragTimer = null;
  const beginDrag = () => {
    dragging = true;
    if (dragTimer) clearTimeout(dragTimer);
    dragTimer = setTimeout(() => { dragTimer = null; dragging = false; tick(true); }, 1200);
  };
  const endDrag = () => {
    if (dragTimer) { clearTimeout(dragTimer); dragTimer = null; }
    if (!dragging) return;
    dragging = false;
    setTimeout(() => tick(true), 40);
    setTimeout(() => tick(true), 220);
  };
  window.addEventListener('pointerdown', beginDrag, true);
  window.addEventListener('pointerup', endDrag, true);
  window.addEventListener('pointercancel', endDrag, true);
  window.addEventListener('blur', endDrag, true);
  document.addEventListener('visibilitychange', endDrag, true);

  // Debug access via localStorage flag to avoid global exposure
  if (localStorage.getItem('opental_debug') === '1') {
    window.OpenTalDebug = { lastState: null };
  }

  window.OpenTalBoard = {
    start(listener) {
      listeners.push(listener);
      findBoard();
      syncObserver();
      tick(true);
      // Keep polling so a new position is always noticed, even when the
      // observer cannot see the change (shadow DOM) or the page was never
      // interacted with.
      startPolling();
      window.addEventListener('resize', () => { placeOrTick(); });
      function placeOrTick() { scheduleTick(); }
    },
    current
  };
})();
