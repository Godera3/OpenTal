/* Watches what the page actually IS, so the engine's game save is correct:
   - context: a puzzle (tactics - never a game) vs a live game vs unknown
   - the human's colour (read from the board detector's bridge state)
   - the official game-over result: resignation, draw, timeout, or the banner
     checkmate - the one piece of truth positions alone cannot reveal

   Everything here is best-effort against a site DOM that changes without
   notice, so it is deliberately conservative: it only fires a game-over event
   on an unambiguous signal and stays silent otherwise (a missed event falls
   back to the engine's boundary/quit save with an unknown result; a false
   one would shred a live game). window.OpenTalGameState exposes the latest
   detection for tuning in the console. Loads after board-detector.js. */

(function () {
  const hostname = location.hostname;
  const isChessCom = hostname.includes('chess.com');
  const isLichess = hostname.includes('lichess.org');
  if (!isChessCom && !isLichess) return;

  const START_PLACEMENT = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR';
  const POLL_MS = 500;

  let lastContext = null;
  let lastPlayer = null;
  let gameOverSent = false;     // one game-over per game until the board resets
  let lastSeen = { context: null, player: null, gameOver: null, reason: '' };

  function sendTrollEvent(event, value) {
    try {
      browser.runtime.sendMessage({ type: 'trollEvent', event: event, value: value });
    } catch (error) { /* background not ready yet */ }
  }

  function humanColor() {
    try {
      const st = window.OpenTalBoard && typeof window.OpenTalBoard.current === 'function'
        ? window.OpenTalBoard.current() : null;
      if (st && (st.player === 'w' || st.player === 'b')) return st.player;
    } catch (error) { /* detector not ready */ }
    return null;
  }

  function boardPlacement() {
    try {
      const st = window.OpenTalBoard && typeof window.OpenTalBoard.current === 'function'
        ? window.OpenTalBoard.current() : null;
      if (st && typeof st.fen === 'string') return st.fen.split(' ')[0];
    } catch (error) { /* ignore */ }
    return null;
  }

  /* ---- context: puzzle vs live game ---- */
  function detectContext() {
    const path = location.pathname;
    if (isChessCom) {
      if (path.indexOf('/puzzle') !== -1 || path.indexOf('/tactics') !== -1) return 'puzzle';
      if (document.querySelector('.puzzle-container, #puzzle-board, [class*="puzzle-outcome"], [class*="puzzle-result"]')) return 'puzzle';
      if (document.querySelector('.board-layout-game, .clock-component, .move-list, .cg-board')) return 'game';
      if (path.indexOf('/live') === 0 || path.indexOf('/game') === 0) return 'game';
      return 'unknown';
    }
    if (isLichess) {
      if (path.indexOf('/training') !== -1 || path.indexOf('/puzzle') !== -1) return 'puzzle';
      if (path.indexOf('/live') === 0 || path.indexOf('/game') === 0) return 'game';
      return 'unknown';
    }
    return 'unknown';
  }

  /* ---- game-over: only fire on an unambiguous result ----
     Returns 'w' | 'b' | 'draw' | null. Relative wording ("You won") is mapped
     through the human's colour; without a known colour those are skipped
     rather than guessed. Absolute wording ("White resigned") stands alone. */
  function detectGameOver() {
    if (!isChessCom) return null;  // lichess game-over: follow-up, not guessed here
    const nodes = document.querySelectorAll(
      '[class*="game-over"], [class*="gameover"], [class*="game_outcome"], ' +
      '.board-layout-game .ui-dialog, [data-testid="game-over"], [class*="promo-bar"] [class*="dialog"]'
    );
    const player = humanColor();
    for (let i = 0; i < nodes.length; i++) {
      const text = (nodes[i].textContent || '').trim().toLowerCase();
      if (!text || text.length > 400) continue;
      // Relative to the human - only mappable when the colour is known.
      if (player) {
        if (/\byou won\b|\byou win\b|\bwon the game\b|\bvictory\b/.test(text))
          return { winner: player, reason: 'won' };
        if (/\byou lost\b|\byou lose\b|\blost the game\b|\bdefeat\b/.test(text))
          return { winner: player === 'w' ? 'b' : 'w', reason: 'lost' };
      }
      if (/\bdraw\b|\bdraw agreed\b|\bby agreement\b|\b1\/2-1\/2\b|\bstalemate\b|\brepetition\b|\b50-move\b|\binsufficient material\b/.test(text))
        return { winner: 'draw', reason: 'draw' };
      if (/white (resigned|wins|won|quit|forfeits)/.test(text))
        return { winner: 'w', reason: 'white' };
      if (/black (resigned|wins|won|quit|forfeits)/.test(text))
        return { winner: 'b', reason: 'black' };
      if (/\byou resigned\b/.test(text) && player)
        return { winner: player === 'w' ? 'b' : 'w', reason: 'resigned' };
    }
    return null;
  }

  function tick() {
    // Context drives everything: a puzzle is never a game.
    const context = detectContext();
    if (context !== lastContext) {
      lastContext = context;
      gameOverSent = false;  // a new page context is a new slate
      sendTrollEvent('context', context);
    }

    // The human's colour, when the bridge knows it.
    const player = humanColor();
    if (player && player !== lastPlayer) {
      lastPlayer = player;
      sendTrollEvent('player', player);
    }

    // A fresh board (start position) means a new game: allow the next result.
    const placement = boardPlacement();
    if (placement === START_PLACEMENT) gameOverSent = false;

    // Game-over, once per game, only on an unambiguous signal.
    if (context !== 'puzzle' && !gameOverSent) {
      const result = detectGameOver();
      if (result) {
        gameOverSent = true;
        lastSeen.reason = result.reason;
        sendTrollEvent('gameover', result.winner);
        lastSeen.gameOver = result.winner;
      }
    }

    lastSeen.context = context;
    lastSeen.player = player;
    if (window.OpenTalDebug) window.OpenTalDebug.gameState = lastSeen;
  }

  // Debug surface for live tuning: window.OpenTalGameState.last / .detect()
  window.OpenTalGameState = {
    get last() { return lastSeen; },
    detect: function () { return { context: detectContext(), gameOver: detectGameOver(), player: humanColor() }; },
    send: sendTrollEvent
  };

  setInterval(tick, POLL_MS);
  tick();
})();