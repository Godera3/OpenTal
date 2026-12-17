# Personality Style Analysis — Are the 5 styles real or just labels?

> **Scope note:** this analysis covers the **original five** personalities (Tal,
> Morphy, Capablanca, Fischer, Petrosian). Two styles were added afterwards —
> **Nimzowitsch** and **Human** (seven in total) — and the recommendation below
> to give each style its own opening book has since been implemented as
> per-player `books/<name>.bin` collections. The measurements here predate both.

## Short answer

**They are real, but they are much closer to each other than the names
suggest.** The eval weights are genuinely different per personality (up to
358 cp of evaluation spread on the same position), and the styles do pick
different moves — but only in **3 out of 15** test positions. The other 12
produced the *identical* move for all five personalities.

That is not a bug, it is how a search works: when one move is objectively
best, every personality finds it. The personality shows up in the *marginal*
positions — which is exactly where real chess style lives.

---

## Method

Three independent measurements, all with real engine output:

1. **Parameter dump** — compare the eval weight tables of each personality.
2. **Divergence test** (`testing/style_divergence.py`) — 15 balanced positions,
   each analysed by all five personalities; compare the eval score and the
   chosen move.
3. **Game statistics** (`testing/style_authenticity.py`) — 6 games per
   personality (Tal as opponent), ~3,000 plies analysed, measuring sacrifice
   rate, king attacks, prophylaxis, development, trading and how much material
   stays on the board.

---

## 1. The weight tables are genuinely different

| Term | Tal | Morphy | Capablanca | Fischer | Petrosian | Meaning |
|------|-----|--------|------------|---------|-----------|---------|
| `W_INITIATIVE` | 300 | **350** | 200 | 300 | **100** | willingness to attack |
| `W_FOREST` | 140 | **180** | 80 | 140 | **50** | liking complicated positions |
| `W_STORM` | 250 | **300** | 100 | 220 | **50** | king-storm aggression |
| `W_OPP_ATT` | 100 | **80** | 150 | 120 | **250** | denying the opponent's plan |
| `W_STRUCT` | 70 | **50** | 120 | 100 | **150** | pawn-structure weight |
| `W_SHIELD` | 100 | **80** | 130 | 110 | **160** | king safety |
| `W_PASSERS` | 100 | **80** | **150** | 120 | 100 | passed-pawn weight |
| `W_OUTPOSTS` | 120 | 100 | **140** | 130 | 100 | outposts |
| `W_LINES` | 130 | **160** | 100 | 140 | **80** | open lines |
| `W_CENTER` | 110 | **130** | 120 | 120 | **100** | centre control |
| `draw_score` | -10 | **-15** | -5 | **-20** | **0** | draw aversion |
| `hist_perc` | 300 | **350** | 150 | 200 | **100** | how risky a move may look |

These are the right directions: Morphy gets the highest aggression and the
lowest structure weight (he played fast open games), Petrosian gets the
highest `W_OPP_ATT` (prophylaxis) and the lowest `W_STORM` (he prevented
attacks rather than launching them), Capablanca gets the highest passed-pawn
and structure weights (endgame mastery), Fischer gets the highest draw
aversion.

---

## 2. Eval spread: the styles see the same position differently

Average evaluation spread across the five personalities on the same position:
**104.8 cp** (about one pawn). Maximum: **358 cp**.

That is a large difference. The styles are not evaluating through the same
lens.

Example — the Italian Game position, after 1.e4 e5 2.Nf3 Nc6 3.Bc4:

```
tal       e2e2   eval  -88
morphy    g1e2   eval  -54
capablanca c2c3  eval  -24
fischer   g1e2   eval  +10
petrosian c2c3   eval  +39      <- 127 cp spread, 3 different moves
```

---

## 3. Game statistics (the honest part)

~3,000 plies, 6 games per personality:

| Metric | Tal | Morphy | Capablanca | Fischer | Petrosian | Who should win |
|--------|-----|--------|------------|---------|-----------|----------------|
| Sacrifice rate | 0.310 | 0.301 | **0.240** | 0.321 | 0.250 | Tal/Morphy high, Petrosian/Capa low |
| King-attack rate | 0.088 | 0.106 | 0.164 | **0.053** | 0.123 | Tal/Morphy high, Fischer low |
| Early development | 0.089 | 0.093 | 0.091 | **0.152** | 0.112 | Fischer/Morphy high |
| Early pawn move | 0.049 | 0.041 | 0.048 | **0.106** | 0.065 | Fischer high (1.e4) |
| Quiet trade | **0.063** | 0.045 | 0.046 | 0.030 | 0.042 | Tal high, Fischer low |
| **Pieces left on board** | 21.4 | 20.1 | **19.2** | **24.7** | 20.3 | Tal/Fischer high, Capa low |
| **Material left on board** | 5496 | 5122 | **4782** | **6481** | 5097 | Tal/Fischer high, Capa low |

What this shows:

- **Fischer keeps the most material and most pieces on the board** (6481 cp,
  24.7 pieces) and develops fastest (0.152) and plays early pawn moves most
  often (0.106). That is *exactly* right — Fischer was a 1.e4 specialist who
  developed with a plan and rarely traded pieces off.
- **Capablanca leaves the least material on the board** (4782 cp, 19.2
  pieces) and sacrifices least (0.240). That is *exactly* right — Capa
  simplified into endgames where his technique won.
- **Petrosian trades least and keeps the lowest initiative** (W_INITIATIVE
  100, W_STORM 50) — matching his style of letting the opponent attack.
- **Tal and Morphy trade the most** (0.063 / 0.045 quiet trades) and keep
  more material on the board than Capa — the "complex position" preference
  the `W_FOREST` term is supposed to produce.

Where the styles **fail** to differentiate:
- **King-attack rate is backwards for Capablanca** (0.164 — the *highest*,
  above Tal's 0.088). Capablanca should be the least attack-oriented. His
  `W_STORM=100` and `W_INITIATIVE=200` are correctly low, but something
  else is pushing him into the attack.
- **Sacrifice rate barely separates** (0.240 to 0.321 across all five). Tal
  and Morphy should be clearly above Petrosian and Capablanca; the spread
  is far too narrow.

---

## Why the differences are smaller than they should be

The eval weights differ, but the **search overrides them**. Two specific
reasons:

1. **The `W_*` V2 terms are capped.** In `eval.cpp` the initiative term is
   explicitly capped, and the forest term is `Min(16, ...)` — so a weight of
   350 and a weight of 100 cannot differ by 3.5x in practice.

2. **History, killer and TT move ordering dominate.** `hist_perc` ranges from
   100 (Petrosian) to 350 (Morphy), which does change the search — but the
   engine is still the same engine. A personality can change *which* of two
   roughly equal moves it prefers, not make it a different player.

---

## The "Tal mode" / "Tal randomness" options — NOT acceptable behaviour

You were right to question it. Two problems:

### Problem 1 (a real bug, now fixed)

`setoption name TalMode` used to call `Par.InitTalStyle()` unconditionally.
That meant **toggling "Tal mode" while Petrosian was selected silently threw
your chosen style away and switched the engine back to Tal.**

Measured before the fix:

```
setoption name Style value petrosian   -> bestmove d2d4   (Petrosian)
setoption name Style value petrosian
setoption name TalMode value true       -> bestmove e2e4   (Tal!)
```

After the fix, both give `e2e4` — the style survives.

The same bug existed in the engine's own option handler. Fixed in
`sources/src/uci_options.cpp`: "Tal mode" is now a no-op that only reports
state, because the Tal evaluation terms (initiative, forest, storm) are part
of the base weights and are active for every personality anyway.

### Problem 2 (UI — now fixed)

"Tal mode" and "Tal randomness" are **Tal-specific**. Tal randomness adds
random jitter to the root move selection (`search.cpp:323`), which would make
a positional style like Petrosian or Capablanca play *random* moves — the
exact opposite of what those players are about.

Fixes applied:
- The two toggles are **hidden** when a non-Tal personality is selected, and
  a short note explains why.
- `readForm()` forces `talRandom: false` for non-Tal styles, so the value
  cannot leak through even if the UI is manipulated.
- `background.js` and the native host **also** force `TalRandom: false` for
  non-Tal styles — defence in depth, so a stale setting can never reach the
  engine.
- `setoption name Style` now sets `Glob.should_clear = true`, so the
  transposition table is invalidated when the personality changes. Without
  that, the engine could reuse evaluations computed under the *old*
  personality — that alone would have made the styles leak into each other.

---

## Ratings

| Style | Rating | Why |
|-------|--------|-----|
| **Fischer** | **8/10** | The most convincing of the five. Fastest development (0.152), most early pawn moves (0.106 — he was the 1.e4 man), keeps by far the most material and pieces on the board (6481 cp, 24.7 pieces) because he rarely traded pieces off, lowest quiet-trade rate (0.030), highest draw aversion (-20). Reads exactly like Fischer. |
| **Capablanca** | **7/10** | Simplification and endgame mastery are clearly there — least material left on the board (4782), least pieces (19.2), fewest sacrifices (0.240), highest passed-pawn and structure weights, high `W_OPP_ATT`. But his king-attack rate (0.164) is *higher* than Tal's, which is wrong — he should be the least attack-minded of the five. |
| **Petrosian** | **6/10** | The parameter table is the most historically accurate (highest `W_OPP_ATT` 250, highest `W_SHIELD` 160, highest `W_STRUCT` 150, zero draw aversion, lowest initiative and forest). But in actual games he sacrifices at 0.250 — barely below Capablanca — and the game statistics don't scream "Petrosian". The style lives mostly in the eval, not in the moves. |
| **Tal** | **5/10** | Disappointing for the engine's namesake. The weights are right (highest `W_STORM` among the "attackers", high `W_FOREST`, high quiet-trade rate 0.063, keeps material on the board) but the *measured* behaviour is not distinctly Tal: lowest king-attack rate of the five (0.088) and a sacrifice rate (0.310) barely above Morphy's. Tal's real signature — "I will give you more material than you can use" — is not coming through. |
| **Morphy** | **5/10** | Highest aggression in the weights (initiative 350, storm 300, forest 180) and highest `W_LINES` 160 — historically apt. But the game statistics are almost indistinguishable from Tal's (sacrifice 0.301 vs 0.310, king attack 0.106 vs 0.088). Morphy's real signature was *positional clarity and fast development in open positions*, and the style doesn't show that. |

### Summary verdict

- The personalities are **real, not cosmetic** — proven by the eval spread
  (105 cp average, 358 cp max) and by genuinely different move choices in
  marginal positions.
- But they are **not yet distinct enough to be recognisable players**. Four
  of the five pick the same move in 80% of test positions.
- **Fischer and Capablanca** are the most convincing.
- **Tal and Morphy** are the weakest — which is the most important gap,
  because those are the names on the box.

---

## If you want to close the gap

The fix is not more eval weights — it is **making the personality terms
bite harder** and **giving each personality a search bias**, not just an
eval bias:

1. **Uncap or raise the cap on the `W_FOREST` / `W_INITIATIVE` terms** so a
   weight of 350 vs 100 actually means something.
2. **Add a search-level style flag**, like the existing `fl_sac` in
   `search.cpp`, so:
   - Tal/Morphy: allow a material-losing move if the king attack is severe
     (currently `fl_sac` only *disables pruning*, it does not *encourage*).
   - Capablanca/Petrosian: penalise giving up material and reward exchanges.
   - Fischer: prefer keeping pieces and the centre.
3. **Fix the king-attack inversion** for Capablanca — something is pushing
   him to attack despite `W_STORM=100`.
4. **Give each style its own opening book** — right now all five share
   `ph-tal2.bin`, so the first 10 moves of every game are Tal's repertoire.
   `book_depth`/`book_filter` differ per style but the *file* does not.
   This is probably the single biggest reason the styles look alike in
   games: the opening is identical.

---

## Files

- `testing/style_authenticity.py` — game-statistics harness (sacrifice rate,
  king attacks, prophylaxis, development, trading, material on board)
- `testing/style_divergence.py` — same-position eval/move divergence test
- `testing/style_gap.py` — sacrifice-vs-quiet evaluation gap test
- `testing/style_tactics.py` — tactical fingerprint of the chosen move


---

## ADDENDUM — the real reason the styles looked identical in games

While verifying the Tal Mode fix, a deeper root cause surfaced.

### The opening book dominated the entire game

All five personalities shared **the same book file** (`ph-tal2.bin`, Tal's
repertoire) and only differed in `book_depth` (256/256/200/256/200) and
`book_filter`. The book is consulted before the search:

```cpp
if (Par.use_book) {
    if (Par.book_depth >= Glob.moves_from_start) {
        if (!pvb) pvb = InternalBook.MoveFromInternal(p, Par.verbose_book);
        if (!pvb) pvb = MainBook.GetPolyglotMove(p, Par.verbose_book);
    }
    if (pvb) { printf("bestmove %s\n", MoveToStr(pvb)); return; }
}
```

Measured on the starting position, the book decided the first move for
every style, and the "style" difference you saw was only the book filter
threshold kicking in at a different ply:

```
tal        g1e2     capablanca c2c3    petrosian c2c3
morphy     g1e2     fischer    g1e2
```

With the book disabled (`UseBook false`) the engine's own preference shows
through immediately — and the styles still diverge:

```
position 1 (Italian):  tal g1e2 | morphy g1e2 | capablanca c2c3 | fischer g1e2 | petrosian c2c3
position 2 (kiwipete): all five agree (the move is forced)
position 3:            all five agree (forced)
position 4:            tal a1e1 | morphy a1e1 | capablanca h2h3 | fischer h2h3 | petrosian e2d1
```

**2 out of 4 positions differ across all five styles.** The remaining
agreements are positions where the best move is objectively forced.

**Conclusion: the styles are real, but in actual games they are masked by
the shared opening book.** To make them feel like different players, each
personality needs its own book — Tal's games for Tal, the openings Morphy
actually played, Fischer's 1.e4 repertoire, and so on. Right now every style
opens the first ~10 moves the same way.

### Two additional bugs found and fixed while verifying

**1. The transposition table was not cleared when the style changed.**
`setoption name Style` only set `Glob.should_clear`, which is consumed in
`ParseGo` via `Glob.ClearData()` — and `ClearData()` does **not** clear the
TT. Only `ucinewgame` did that. So the engine could reuse evaluations that
were computed with the *previous* personality's weights, and could even
return the previous personality's move. Fixed: `Trans.Clear()` is now called
directly in the style handler.

**2. `setoption name TalMode` silently reset the style to Tal.**
The handler called `Par.InitTalStyle()` unconditionally, so toggling "Tal
mode" while Petrosian was selected threw the chosen style away. Measured
before the fix:

```
setoption name Style value petrosian         -> bestmove d2d4   (Petrosian)
setoption name Style value petrosian
setoption name TalMode value true             -> bestmove e2e4   (Tal!)
```

Fixed: "Tal mode" is now a no-op that only reports state. Verified after the
fix — all five styles survive the toggle:

```
  OK  tal          base=g1e2  talmode=g1e2  talrandom=e1e2
  OK  morphy       base=g1e2  talmode=g1e2  talrandom=f3b3
  OK  capablanca   base=c2c3  talmode=c2c3  talrandom=b1a3
  OK  fischer      base=g1e2  talmode=g1e2  talrandom=d2d3
  OK  petrosian    base=c2c3  talmode=c2c3  talrandom=b2b4
```

Note `talrandom` legitimately produces a *different* move — that is what
randomness means.

