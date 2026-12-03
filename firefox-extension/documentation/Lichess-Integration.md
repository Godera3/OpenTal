# Lichess.org integration

Verified 2026-12-03 against the live site and policy pages.

Lichess.org uses **chessground** (`lichess-org/chessground`). The extension
matches `https://lichess.org/*`, runs the same `board-detector.js` +
`overlay.js`, and feeds the same native-messaging OpenTal bridge. No
Lichess-specific engine code is needed: the content script emits a FEN and the
overlay is identical.

## What was verified

Rendered `https://lichess.org/analysis` in headless Firefox (puppeteer-core +
system Firefox) and loaded the unpacked extension end-to-end against the real
native host + `opental` binary:

- Board element `<cg-board>` inside `<div class="cg-wrap cgv1
  orientation-white|orientation-black ...">`, under `<cg-container>`.
- Pieces rendered as `<piece class="white pawn" style="transform:
  translate(Xpx, Ypx);">`. Tag `piece`, classes `white|black` +
  `pawn|knight|bishop|rook|queen|king`, plus `class="ghost"`. No `square-NN`
  classes, no inline `left/top`. Square size = board px width / 8. `translate`
  accepts `px` (used) or `%`. `Y` omitted means `translate(X)`.
- Orientation class on `.cg-wrap`: `orientation-white` / `orientation-black`.
- No `flipped` attribute on `cg-board`. No side-to-move class in the DOM.
- `<square class="last-move">` markers appear on moves.
- Lichess CSP `script-src 'unsafe-eval' 'nonce-…' 'self'`. Content scripts run
  isolated; page-bridge injection may be blocked, which is fine (see below).

**No usable FEN API on game pages.** `window.lichess` is exposed, but:

- `window.lichess.chessground` is the Chessground *constructor*, no instance.
- `cg-board` carries no game reference.
- On `lichess.org/analysis`, `window.lichess.analysis` exposes only
  `playUci`, `navigate`, and `data`; `data` is a function returning
  `{ game }`, and `game.fen` is the **starting** FEN, not the current node.
- No `window.game` / `window.chessboard`. The `page-init-data` JSON block is
  consumed and removed by Lichess after load.

So `board-detector.js` reads piece placement directly from DOM (`fromLichessDom`)
and needs no page-context bridge on Lichess.

## How `fromLichessDom` reconstructs FEN

Reads every `<piece>` in `cg-board`, maps `white/black` + role to FEN letters,
computes `file`/`rankFromTop` from `transform: translate`, applies
`orientation-black` flip, and emits `placement turn castling - 0 1`:

- **Placement:** exact, from DOM.
- **Side to move:** no DOM marker. Tracked across emissions: flip `w`/`b` on a
  clean single-move transition (reuses `deriveUciMove`), keep on no change,
  reset to `w` from the start position, and **do not flip on an unreliable
  jump** (Lichess analysis navigation can change many squares at once; move
  history resets, as on Chess.com).
- **Castling rights:** inferred from king on `e1`/`e8` + rook on original
  corner. **Approximation** — it cannot tell whether king/rook already moved,
  so rights may be over-reported. Castling *itself* is still detected for move
  tracking (`deriveUciMove` recognises `e1g1`/`e1c1`/`e8g8`/`e8c8`).
- **En-passant square:** always `-`. **Approximation**; a double-pushed pawn's
  ep square is not emitted. En-passant captures are still detected for move
  tracking (3-square diff).
- **Halfmove / fullmove:** `0 1` placeholders; OpenTal's search does not need
  them and the native host keys on placement + turn.
- **Variants:** standard chess intended. Lichess Crazyhouse/antichess/atomic/
  etc. placements are read but rule variants are not modelled; castling
  inference assumes standard chess. Out of scope.

**Transient frames.** Chessground animates; during a double-push/animation a
one-frame intermediate placement can be emitted. It is immediately superseded;
the OpenTal native host cancels stale searches (`stop`, generation counter,
`_collect` drops stale lines), and the **engine position uses `fen`, not
`moves`**, so final engine input is unaffected. `moveHistory` (`state.moves`,
used only for the opening-name label) can reset on a transient; it is safe.

**`state.moves` on Lichess is best-effort.** The native host only uses `moves`
when `fen == "startpos"`; on Lichess a full `position fen …` is always sent.
`moves` is not required for correct analysis here.

## Page-bridge

`page-bridge.js` is injected on both sites but only produces output on
Chess.com. On Lichess `findGame()` finds no site game object and emits nothing;
`fromLichessDom()` is the Lichess source. If page CSP blocks page-bridge
injection on Lichess, nothing breaks — it was already a no-op. Content-script
DOM reads are not blocked by page CSP.

## Fair-play boundary — Lichess is stricter than Chess.com

Verified against https://lichess.org/page/fair-play and https://lichess.org/faq
on 2026-12-03. **This is materially stricter than Chess.com.** Chess.com
explicitly exempts computer-bot games and unrated puzzles; **Lichess does not
have an equivalent blanket exemption.**

Lichess Fair Play:

- "We prohibit the use of any external assistance used whilst a game you are
  involved in is ongoing, which has the effect of improving your knowledge,
  calculation ability, or otherwise gives you an unfair advantage… using a
  chess engine, opening books, endgame tablebases, receiving move
  recommendations…" Engine use in **correspondence** games is still prohibited
  (only opening explorer/books are allowed there).
- "We prohibit the use of any program or browser extension that assists with
  playing moves. The only legal ways to play moves on Lichess are with the
  official Lichess APIs for Boards and Bots, or by interacting directly with
  the official Lichess graphical user interface (GUI). Programmatic usage of
  the GUI for playing moves is forbidden. However, custom styles and graphical
  tweaks of the play interface are allowed, using CSS."

Rules grid (website/app, verbatim column "Chess engine"):

| In this game… | Chess engine |
|---|---|
| **Any game vs the Lichess AI** | **YES** |
| Real-time game, rated or casual | NO |
| Correspondence game, rated or casual | NO |
| **Game vs a Lichess Bot account** | **NO** (unlike Chess.com bots) |

(Programmatic *move-making* is separate: allowed via official Board/Bot APIs,
not via this extension. Puzzles are not listed; not assumed exempt.)

**Reading of the policy this extension adopts, stated honestly:** Lichess
permits *engine assistance* in games vs the Lichess AI, and prohibits engine
assistance in every ongoing game against any human and against Lichess Bot
accounts. It separately prohibits browser extensions that assist with playing
moves while permitting custom CSS and graphical tweaks. This extension
**never makes a move** — it is read-only and draws arrows — but it is not
"CSS-only". Combined, the safe reading is **not** identical to Chess.com's
"you're free to experiment." 

Conservative recommendation for Lichess:

- Use it on the **Lichess analysis board** (`lichess.org/analysis`, including
  analysis of a finished game) where no game you are in is ongoing — Lichess
  itself runs Stockfish there.
- **Do not use it in any ongoing game**, rated or casual, against any human.
- **Do not use it against Lichess Bot accounts.**
- Even in **games vs the Lichess AI**, note the "no browser extension that
  assists with playing moves" clause and the separate engine carve-out; where
  in doubt, prefer Lichess's own built-in engine. Treat any Lichess use as
  your own responsibility under Lichess's current policy, which can change.

**Bottom line:** the integration is implemented and verified technically, but
unlike the Chess.com bot-game safe zone, **no equivalent Lichess safe zone for
a third-party overlay is clearly guaranteed by Lichess's policy.** The
documentation states the policy; it does not enforce it. This tool stays
local, read-only, no autoplay, no accounts. Enforcement on Lichess can include
flagging for engine assistance / play-extension use. Check
https://lichess.org/page/fair-play yourself before use.

## Not added on Lichess

- No training-data downloader (the Chess.com PubAPI downloader is separate and
  Chess.com-specific; Lichess has its own API but none is wired here).
- No puzzle carve-out (not in Lichess's rules grid).
- No autoplay, no move-making, no accounts, nothing sent to Lichess.
