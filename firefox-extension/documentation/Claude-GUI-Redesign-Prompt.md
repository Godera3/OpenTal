# Claude prompt — OpenTal overlay GUI + arrow redesign

Copy everything below the line into Claude (Claude Code or claude.ai with the
repo attached). It is written so a visual redesign cannot break the analysis
pipeline. Update the file paths if you work from a different checkout.

---

You are redesigning the VISUAL layer of OpenTal's Firefox extension overlay.
OpenTal is a chess engine (Rodent-derived) with five personalities (tal,
morphy, capablanca, fischer, petrosian). The extension draws best-move arrows
on chess.com / lichess boards and shows a small settings panel. Your job:
make the GUI and the arrows **far more beautiful** while keeping every
existing behavior working.

## Files

- `firefox-extension/source/content/overlay.js` — the file you redesign.
  It contains ALL of: injected CSS, shadow-DOM markup, SVG arrow rendering,
  settings panel logic, and the analysis-result rendering.
- Read-only reference (do NOT change): `source/background/background.js`
  (message protocol) and `native-host/opental_native_host.py`.

## Hard constraints (breaking any of these breaks the product)

1. Single content-script file, no external dependencies, no network calls,
   no frameworks. Plain JS + inline CSS in a shadow root (`:host { all: initial; }`).
2. The board SVG uses `viewBox="0 0 8 8"` with `preserveAspectRatio="none"`.
   Square centers come from the existing `squareCentre()` helper, including
   board-orientation flips. Keep that math or an equivalent.
3. Keep every element `id` used by the JS (`badge`, `gear`, `panel`, `arrows`,
   `lines`, all setting inputs) — or update every reference consistently.
4. Settings schema is fixed (the background persists these keys):
   `searchMode, movetime, depth, hash, threads, multiPv, lineOpacity1,
   lineOpacity2, lineOpacity3, useBook, talMode, talRandom, ponder, style`.
   The three `lineOpacityN` sliders (0–100) must keep working per PV line.
5. Analysis results arrive as `{type:'analysis', id, bestmove, score, mate,
   lines:[{move,pv,score,mate}]}`. `lines` may be EMPTY on opening-book hits:
   then a single arrow is drawn from `bestmove` and the badge shows
   `book · <opening name>` (see `openingName()`). Preserve that.
6. The badge format is `<move> · <score> · White to move (you)` with NO engine
   name prefix. Do not re-add "TAL" or any branding to it.
7. Stale/superseded-request handling, the save/autosave flow, and all
   `browser.runtime.sendMessage` calls stay semantically identical.
8. Arrows must have `pointer-events: none` and never block board input.
   Everything must remain legible on both light and dark board themes and
   at any board size (the SVG scales with the board element).

## Current design (your starting point)

- Dark glassmorphism: gold `#ffd166` accent, blurred `rgba(10,10,14,0.78)`
  surfaces, pill badge top-left, gear button top-right, settings panel with
  range sliders and toggle grid.
- Arrows: straight shaft line + polygon head per PV. PV1 `#60a5fa` (blue),
  PV2 `#ffd166` (gold), PV3 `#c4b5fd` (lavender), round linecaps, per-PV
  opacity attributes. It works but looks plain: no curves, no gradients,
  no animation, flat arrowheads.

## Design goals — GUI

- A premium, modern look of your choosing (refined glass, subtle depth,
  elegant typography). It should feel like a polished pro tool, not a dev
  demo. Keep the compact footprint: badge + gear + collapsible panel.
- Smooth, short (150–250 ms) transitions for panel open/close, value
  changes and badge updates. Respect `prefers-reduced-motion`.
- Clear visual hierarchy: the best move and its score dominate, secondary
  PV lines are quieter, settings are grouped and scannable.
- Accessible contrast (WCAG AA for text on the panel), keyboard-focusable
  controls, sensible hit targets.

## Design goals — arrows (this is the headline request)

- **Curved shafts** (quadratic/cubic Bézier), and knight moves should arc
  gracefully rather than cutting across squares.
- **Gradient strokes** along the shaft, a **subtle glow / soft shadow**
  (SVG filters are fine), and arrowheads shaped proportionally to the
  shaft width with smooth joins.
- A brief **draw-on animation** (fade/slide/stroke-dash) when a new best
  move arrives, without replaying it on every info update.
- A clear PV hierarchy: PV1 boldest, PV2/PV3 progressively quieter, all
  still honoring the per-PV opacity settings and the existing color
  identity (or propose a better palette and justify it).
- Crisp at any scale, no filter-induced performance jank while the board
  is being dragged/resized.

## Acceptance checklist (verify before you finish)

- [ ] Full replacement `overlay.js` provided (or clearly split files with
      updated manifest references — prefer single file).
- [ ] No "TAL" text in the badge; book hits show `book · <opening>`.
- [ ] Empty-`lines` book results still draw one arrow.
- [ ] All settings load/save exactly as before; per-PV opacity works.
- [ ] `node --check overlay.js` passes; no console errors in Firefox.
- [ ] Arrows render correctly on flipped boards and on knight moves.
- [ ] No new network requests, no new dependencies.

Work in a branch or provide a diff, and include a short rationale for your
design choices. Do not touch the engine, the native host, or background.js.

---

End of prompt.
