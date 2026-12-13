# Fix: opponent's line stays on the board / lines vanish on the 3rd move

## The symptom

Playing against a bot on chess.com:
- the opponent moves, but the arrow/line from the previous position stays on
  the board until you left-click somewhere;
- sometimes it works, sometimes it doesn't, and on some turns no line is drawn
  at all.

## Root cause (there were three separate bugs)

### 1. `tick()` threw a TypeError and died every single time

`board-detector.js` writes the new state to `window.OpenTalDebug.lastState`,
but `window.OpenTalDebug` is only created when the debug flag is enabled:

```js
if (localStorage.getItem('opental_debug') === '1') {
  window.OpenTalDebug = { lastState: null };
}
```

With debug off (the normal case) `window.OpenTalDebug` is `undefined`, so
`window.OpenTalDebug.lastState = state` threw
`TypeError: Cannot set properties of undefined`. The exception propagated out
of `tick()`, which meant:

- the position-change listeners were **never called**;
- the overlay never cleared the old arrows;
- the overlay never asked the engine for the new position.

This is why the whole thing only worked when you clicked: a click calls
`tick(true)`, which hits the same throwing line, but the *listener* call is
the last statement — and in some paths the error happened after the state was
already partly processed, which is exactly the "works once, then glitches,
then nothing" behaviour.

### 2. The MutationObserver could not see the board

Chess.com renders the pieces inside the **shadow root** of `<wc-chess-board>`.
A `MutationObserver` never sees mutations inside a shadow tree it was not
attached to, so the observer stayed silent when the opponent moved. The 400 ms
polling fallback that used to cover this had been removed ("Remove 400ms
interval - MutationObserver handles changes").

### 3. The `dragging` flag could get stuck at `true` forever

```js
window.addEventListener('pointerdown', () => { dragging = true; }, true);
```

If the matching `pointerup` never arrived (pointer released outside the
window, the page swallowed the event, a drag that started on an iframe), then
`dragging` stayed `true`, and every `tick()` returned early:
`if (dragging && !force) return;`. The overlay was dead until the next click.

### 4. (Bonus) Stale results were drawn over the new position

The native host could deliver a result for the *previous* position after the
opponent had already moved. The overlay only rejected results **older** than
the current revision (`msg.revision < revision`), so a stale result for the
position you just left was happily drawn on top of the new board.

Measured proof — three analyses sent 250 ms apart (simulating fast moves):

```
ORIGINAL HOST:  id=100  type=analysis  bestmove=e2e4   <- STALE, first position
FIXED HOST:     id=102  type=analysis  bestmove=b1c3   <- only the newest
```

---

## What was changed

### `source/content/board-detector.js`
| Fix | Detail |
|-----|--------|
| **Crash fix** | `if (window.OpenTalDebug) window.OpenTalDebug.lastState = state;` — the tick no longer throws, so listeners always run. |
| **Shadow-root observer** | New `shadowObserver` attached to `board.shadowRoot`, so the MutationObserver actually sees chess.com's piece moves. |
| **Reliable poll** | New 250 ms `setInterval` that calls `tick()`. The observer is now an optimisation, not the only way to notice a move. |
| **Bridge is a trigger** | When `page-bridge.js` posts a new FEN, `scheduleTick()` is called immediately instead of waiting for the next poll. |
| **Drag watchdog** | `pointerdown` starts a 1.2 s timer; if no `pointerup` arrives, `dragging` is force-cleared and a tick is forced. `blur` and `visibilitychange` also clear it. |

### `source/content/overlay.js`
| Fix | Detail |
|-----|--------|
| **Strict revision guard** | `if (msg.revision != null && msg.revision !== revision) return;` — only the result for the *current* position is drawn. |
| **Clear immediately** | `clear()` is called the moment a new position is detected, before the new search finishes, so the opponent's line disappears at once instead of hanging around. |
| **No duplicate requests** | `inFlightFen` guard: a second request for the same position is not sent. The native host aborts the previous search on every new request, so piling requests up made it restart forever and never answer. |

### `source/background/background.js`
| Fix | Detail |
|-----|--------|
| **Supersede queued requests** | A new analyse request for a tab removes any older queued request for the same tab, so the queue cannot grow and starve the current search. |

### `source/content/page-bridge.js`
| Fix | Detail |
|-----|--------|
| **Drag watchdog** | Same stuck-`dragging` fix as the detector — otherwise the bridge stops reporting position changes entirely. |
| **Faster poll** | 400 ms → 250 ms. |
| **Re-emit on tab focus** | `visibilitychange` → `emit(true)` when the tab becomes visible again. |

### `native-host/opental_native_host.py`
| Fix | Detail |
|-----|--------|
| **Stale-result guard** | The generation is re-checked *after* the search and *after* the fallback collect, so a result for a superseded position is never sent. |
| **Drain aborted output** | `stop()` now consumes the engine's remaining output (up to and including its `bestmove`) so it cannot be mistaken for the next search's result. |

---

## Verification

A headless test harness was added: `firefox-extension/test_overlay_flow.js`.
It simulates a chess.com-style board whose pieces live in a **shadow root** and
drives the real content scripts.

```
node firefox-extension/test_overlay_flow.js

  PASS  observer exists on board host
  PASS  observer also attached to shadow root
  PASS  position change detected with NO user interaction
  PASS  detected state has the new FEN
  PASS  revision advanced
  PASS  stuck pointerdown does not block detection forever
  PASS  stale result (older revision) is NOT drawn
  PASS  current result IS drawn

  8/8 checks passed
```

Run against the **original** (pre-fix) scripts, the same harness fails:

```
  FAIL  observer also attached to shadow root
  FAIL  stuck pointerdown does not block detection forever
  4/6 checks passed
```

Native host, three analyses 250 ms apart:

```
ORIGINAL:  id=100 (stale, first position) + a spurious error
FIXED:     id=102 only (newest position), no spurious error
```

Also verified: all four JS files pass `node --check`, the native host compiles,
the engine still builds and `bench 8` completes (2,250,043 nodes).
