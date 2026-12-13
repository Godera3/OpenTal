(function () {
  if (window.__opentalBridgeInstalled) return;
  window.__opentalBridgeInstalled = true;

  function findBoardElement() {
    return document.querySelector('wc-chess-board, chess-board, cg-board');
  }

  function findGame() {
    const board = findBoardElement();
    if (board && board.game) return board.game;
    try {
      if (window.chessboard && typeof window.chessboard.getRelationship === 'function') {
        const game = window.chessboard.getRelationship().game;
        if (game) return game;
      }
    } catch (error) { /* unavailable */ }
    try {
      if (window.game && typeof window.game.fen === 'function') return window.game;
    } catch (error) { /* unavailable */ }
    return null;
  }

  function readFen(game) {
    if (!game) return null;
    try {
      if (typeof game.getFEN === 'function') return String(game.getFEN());
      if (typeof game.fen === 'function') return String(game.fen());
      if (typeof game.getFen === 'function') return String(game.getFen());
      if (game.state && typeof game.state.fen === 'string') return game.state.fen;
    } catch (error) { /* stale during navigation */ }
    return null;
  }

  function normalizeTurn(value) {
    if (value == null) return null;
    if (value === 1 || value === '1' || value === 'w' || value === 'white') return 'w';
    if (value === 2 || value === '2' || value === 'b' || value === 'black') return 'b';
    return null;
  }

  function readTurn(game) {
    if (!game) return null;
    const candidates = ['getTurn', 'turn', 'getSideToMove', 'getPlayingTurn'];
    for (const name of candidates) {
      try {
        if (typeof game[name] === 'function') {
          const turn = normalizeTurn(game[name]());
          if (turn) return turn;
        }
      } catch (error) { /* ignore */ }
    }
    return null;
  }

  function applyTurnToFen(fen, turn) {
    if (!fen || !turn) return fen;
    const parts = String(fen).split(' ');
    if (parts.length < 2) return fen;
    parts[1] = turn;
    return parts.join(' ');
  }

  function readFlipped(game) {
    try {
      if (game && typeof game.getIsFlipped === 'function') return !!game.getIsFlipped();
    } catch (error) { /* ignore */ }
    const board = findBoardElement();
    if (board) {
      try {
        if (typeof board.flipped === 'boolean') return board.flipped;
      } catch (error) { /* ignore */ }
      try {
        if (board.getAttribute && board.getAttribute('flipped') != null) {
          const value = board.getAttribute('flipped');
          return value === '' || value === 'true' || value === 'flipped';
        }
      } catch (error) { /* ignore */ }
      if (board.classList && board.classList.contains('flipped')) return true;
    }
    return null;
  }

  function readPlayerColor(game) {
    const tryColor = (value) => {
      if (value == null) return null;
      if (typeof value === 'object') {
        if ('playingAs' in value) return tryColor(value.playingAs);
        if ('color' in value) return tryColor(value.color);
      }
      const n = normalizeTurn(value);
      if (n) return n;
      const s = String(value).toLowerCase();
      if (s === 'white') return 'w';
      if (s === 'black') return 'b';
      return null;
    };

    const sources = [game];
    try {
      if (window.chessboard && typeof window.chessboard.getRelationship === 'function') {
        const rel = window.chessboard.getRelationship();
        if (rel) sources.push(rel, rel.game);
      }
    } catch (error) { /* ignore */ }
    try {
      const board = findBoardElement();
      if (board && board.game) sources.push(board.game);
    } catch (error) { /* ignore */ }

    // Only explicit "playing as" signals. Avoid ambiguous turn/view/orientation APIs and flipped fallbacks.
    const methods = ['getPlayingAs', 'getPlayingAsColor', 'getPlayerColor', 'getMyColor', 'getUserColor'];
    const props = ['playingAs', 'playingAsColor', 'playerColor', 'myColor', 'userColor'];

    for (const src of sources) {
      if (!src) continue;
      for (const name of methods) {
        try {
          if (typeof src[name] === 'function') {
            const c = tryColor(src[name]());
            if (c) return c;
          }
        } catch (error) { /* ignore */ }
      }
      for (const name of props) {
        try {
          const c = tryColor(src[name]);
          if (c) return c;
        } catch (error) { /* ignore */ }
      }
    }
    return null;
  }

  let lastEmitted = '';
  let dragging = false;

  function emit(force) {
    if (dragging && !force) return;
    const game = findGame();
    let fen = readFen(game);
    if (!fen) return;
    const turn = readTurn(game);
    if (turn) fen = applyTurnToFen(fen, turn);
    const flipped = readFlipped(game);
    const player = readPlayerColor(game);
    const payload = fen + '|' + (flipped === null ? '' : String(flipped)) + '|' + (turn || '') + '|' + (player || '');
    if (!force && payload === lastEmitted) return;
    lastEmitted = payload;
    window.postMessage({
      source: 'opental-bridge',
      fen,
      flipped,
      turn,
      player
    }, window.location.origin);
  }

  let scheduled = false;
  function scheduleEmit() {
    if (dragging || scheduled) return;
    scheduled = true;
    setTimeout(() => { scheduled = false; emit(); }, 120);
  }

  setInterval(() => emit(), 250);
  if (document.documentElement) {
    new MutationObserver(scheduleEmit).observe(document.documentElement, {
      childList: true, subtree: true
    });
  }

  // A pointerdown with no matching pointerup would leave `dragging` stuck at
  // true and the bridge would stop reporting position changes forever.
  let dragTimer = null;
  const beginDrag = () => {
    dragging = true;
    if (dragTimer) clearTimeout(dragTimer);
    dragTimer = setTimeout(() => { dragTimer = null; dragging = false; emit(true); }, 1200);
  };
  const endDrag = () => {
    if (dragTimer) { clearTimeout(dragTimer); dragTimer = null; }
    if (!dragging) return;
    dragging = false;
    setTimeout(() => emit(true), 30);
    setTimeout(() => emit(true), 180);
  };
  window.addEventListener('pointerdown', beginDrag, true);
  window.addEventListener('pointerup', endDrag, true);
  window.addEventListener('pointercancel', endDrag, true);
  window.addEventListener('blur', endDrag, true);
  document.addEventListener('visibilitychange', endDrag, true);
  window.addEventListener('load', () => emit(true));
  document.addEventListener('visibilitychange', () => {
    if (!document.hidden) emit(true);
  });
  emit(true);
})();