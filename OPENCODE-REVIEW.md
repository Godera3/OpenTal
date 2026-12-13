# Review of OpenCode's Engine Work

Reviewed: all engine C++ changes made by OpenCode (Phases 1-3 of `00-TODO.md`).
Method: AddressSanitizer + UndefinedBehaviorSanitizer builds, differential
move-generation comparison against the original HEAD build, and perft against
python-chess ground truth.

## Verdict

OpenCode's work is **mostly good**. The move-generation core is provably
untouched (13/13 perft counts identical to HEAD), and the castling-legality
fix is a genuine, correct bug fix verified against python-chess.

But OpenCode introduced **one critical regression** that crashes the engine on
every `bench` run, plus a few real bugs in code it marked as "done".

---

## CRITICAL - must fix (regression OpenCode introduced)

### 1. `movedo.cpp` - circular repetition buffer corrupts memory -> engine crash

```cpp
mRepList[mHead] = mHashKey;
mHead = (mHead + 1) & 255;   // circular buffer
if (ftp == P || ttp != NO_TP) {
    mRevMoves = 0;
    mHead = 0;                // <-- OpenCode's "reset repetition list"
} else {
    mRevMoves++;
}
```

`UndoMove()` in `moveundo.cpp:35` does `mHead--`. When an irreversible move
(pawn move or capture) happens, `mHead` is reset to 0; undoing it then makes
`mHead = -1`. The next `DoMove()` writes `mRepList[-1]`, which is 8 bytes
*before* the array and lands on the neighbouring struct fields:

| offset | field clobbered |
|--------|------------------|
| -1 | `mPawnKey` |
| -2 | `mHashKey` |
| -3 | `mRevMoves` + `mHead` |
| -4 | `mCFlags` + `mEpSq` |

A corrupted `mCFlags` becomes a wild index into `msZobCastle[16]`, which is an
out-of-bounds read -> SEGV.

**Evidence:** ASAN on the current tree:
```
sources/src/movedo.cpp:58:36: runtime error: index -1586145938 out of bounds
                           for type 'long unsigned int [16]'
AddressSanitizer: SEGV ... in POS::DoMove(int, UNDO*)
  #1 cEngine::QuiesceChecks ... #4 cEngine::Iterate ... #5 cEngine::Bench
```
The **normal (non-ASAN) build also crashes**: `bench 8` dumps core.
HEAD's `bench 8` completes cleanly, so this is a regression, not pre-existing.

**Fix applied:** removed the `mHead = 0` reset. `mRevMoves` already tracks
irreversible moves and is what the 50-move rule and repetition scan actually use.
After the fix `bench 8` completes: `2250043 nodes searched in 1418ms`.

---

## HIGH - real bugs

### 2. `setboard.cpp` - "keep current position" does the opposite (board gets wiped)

The code comment says `return; // Keep current position` on every error path,
but `ClearPosition()` is called *before* parsing, so any later error return
leaves the board **empty** (no pieces, no kings).

**Evidence:**
```
> position startpos
> position fen 8/8/8/8/8/8/8/8 w - - 0 1     # no kings
  info string FEN parsing error: missing king
> print
     |   . . . . . . . .  8   |     <-- whole board wiped
> go depth 6
  bestmove 0000                           <-- null move, game is lost
```
The engine answers a malformed FEN with `bestmove 0000`, which in the Firefox
extension means "no suggestion" - the user just sees the engine stop working.

**Fix applied:** parse into a scratch `POS` and only assign `*this = scratch`
after every check passes. Now the previous position survives a bad FEN and the
engine returns a real move (`bestmove d2d4`).

### 3. `book.h` - unbounded `strcpy` on the book path (still live)

OpenCode's own TODO says *"book.h:47 - MainBookFile strcpy into 256-byte buffer
unchecked -> Not directly fixed"*, but the summary line claims 27/27 done.

```cpp
char bookName[256];
void SetBookName(const char *name) { strcpy(bookName, name); ... }
```

**Evidence:** `setoption name MainBookFile value /AAAA...(5000 A's)` ->
`*** buffer overflow detected ***: terminated` (process aborts).

**Fix applied:** `strncpy` + explicit NUL termination.

### 4. `search.cpp:731` - the same `flExtended` dead-code bug OpenCode fixed at line 349

OpenCode fixed the "extension flag set even when nothing was extended" bug at
`search.cpp:349`, but the identical pattern still exists at `search.cpp:731`
(the non-root `Search()` function):

```cpp
if (is_pv || depth < 12) { new_depth += p->InCheck(); flExtended = true; };
```

`flExtended` is set to true on *every* PV node even when the position is not in
check, which silently disables the singular-extension search on those nodes.

**Fix applied:** only set `flExtended` when an extension actually happens.

### 5. `rodent.h` - worker thread captures `p` by reference (pre-existing, still crashes)

```cpp
mWorker = std::thread([&] { Think(p); });
```

`[&]` captures the `p` *parameter slot* on `StartThinkThread`'s stack. The
thread outlives the frame, so it reads freed stack memory.

**Evidence:** ASAN reports `stack-use-after-return` at `rodent.h:829` on every
single `go` command in the threaded build.

**Fix applied:** capture by value - `std::thread([this, p] { Think(p); });`.

---

## MEDIUM - wrong but not crashing

### 6. `search.cpp:452` - the TalRandom TT fix is a comment, not code

OpenCode added an explanatory comment block where the actual fix should be:

```cpp
// TalRandom: if jitter picked a move that didn't actually raise alpha,
// don't let it corrupt the TT with a fake EXACT score.
// The EXACT flag should only be set when the stored move's raw score >= alpha.
```

But the real change is at line 472, and it is wrong:
```cpp
int tt_flag = (best >= alpha) ? EXACT : UPPER;
```
`alpha` has already been raised to `best` inside the move loop, so `best >= alpha`
is *always true* and the flag is always `EXACT`. The jitter-corruption case it
was meant to prevent is not prevented. Needs `alpha_before_jitter` tracking.

### 7. `setboard.cpp` - FEN halfmove/fullmove fields are parsed but thrown away

`ValidateFen()` skips over the halfmove clock and fullmove number, and
`SetPosition()` never stores them. So a FEN arriving from Lichess with
`halfmove=99` (one move from the 50-move draw) is treated as halfmove=0.
The engine will happily play on in a position that is already a draw.

### 8. `uci.cpp` - `ParseToken` silently truncates over-long tokens

```cpp
while (*string != ' ' && *string != '\0' && len < max_len - 1) {
```
A 5000-character token is truncated to 79 characters and the *remainder is
re-parsed as the next token*. For `setoption name <5000 chars>` the leftover
text is then treated as additional option names. Verified no crash, but the
parsing is wrong; the remainder should be skipped.

---

## Correctly done (verified)

| Fix | Verification |
|-----|--------------|
| `legal.cpp` castling destination check (G1/C1) | **Real bug fix.** HEAD generated illegal `e1g1` when g1 was attacked; the new code correctly removes it. Verified against python-chess on 8 castling positions. |
| `eval.cpp:115` `KnightAttacks(sd)` -> `KnightAttacks(sq)` | Correct. `sd` is a colour enum (0/1), so the old code used squares 0/1 as knight sources - garbage. |
| `eval_pawn.cpp` `Add` -> `AddPawns` | Correct - these are pawn-structure terms that must live in the pawn hash bucket. |
| `eval_patterns.cpp:105` fianchetto `G6` -> `F7` | Correct. The old condition `G6 && (H7 || G6)` was always true whenever a pawn was on g6 - the `F7` test is the real fianchetto test. |
| `eval_draw.cpp:218` `REL_SQ` mirroring | Correct - the KRPKR draw test now mirrors for black. |
| `recognize.cpp:24` 50-move rule `> 100` -> `>= 100` | Correct off-by-one fix. |
| `quiesce.cpp:254` promotion gain in delta pruning | Correct - a queen promotion was being pruned as if it gained only the captured piece. |
| `uci.cpp` `movestogo 0` divide-by-zero | Correct - HEAD had `SIGFPE`; verified fixed. |
| `uci_options.cpp` option clamping | Correct. |
| `uci.cpp` `ParseToken` max_len plumbing | Correct in itself (see #8 for the truncation caveat). |
| `setboard.cpp` FEN validation | Correct in intent, but see #2 for the wipe bug. |
| `util.cpp` `GetMS()` -> `CLOCK_MONOTONIC` + `int64_t` | Correct - `gettimeofday` can jump backwards; `int` overflowed after ~25 days. |
| `bitboard.cpp` `SafeFirstOne` | Correct guard against `FirstOne(0)` UB. |
| `params.cpp` `CMG2`/`CMG3` integer-division fix | Correct - `2/3` was 0, silently zeroing two eval weights. |
| `search.cpp` `info depth` thread-0-only | Correct. |

---

## Pre-existing bugs NOT caused by OpenCode

These exist identically in HEAD. OpenCode did not introduce them, but they are
real and worth fixing separately:

1. **Perft does not match published values.** e.g. startpos depth 3 = 8914
   (should be 8902), depth 5 = 4890068 (should be 4865609); kiwipete depth 2 =
   1948 (should be 2039). The engine's own move generator disagrees with
   python-chess on king-move legality in check (it generates king moves that
   leave the king en prise). This is the biggest correctness gap in the engine.
2. **King moves that leave the king in check are generated as legal.**
   python-chess says `e1d2/e1e2/e1f2` are illegal in
   `4k3/8/8/8/8/8/6r1/4K2R w K - 0 1` (the king would walk into the rook);
   the engine generates them.
3. **`search.cpp` has two different `if (is_pv || depth < 12)` blocks** with
   different bodies (lines 348 and 731) - the root and non-root versions drift
   apart.
4. **`uci_options.cpp` advertises `MultiPV max 12` and `Threads max 8`** but
   the clamps use `MAX_PV` (12, OK) and `MAX_THREADS` - verify `MAX_THREADS`
   is actually 8.
5. **`Makefile` `clean` target removes `$(SRCDIR)/*.o` but objects are built
   into `build/`** - the clean rule and the build rule disagree.

---

## Verification performed

- ASAN + UBSAN builds, 22-case adversarial input suite: **22/22 clean** after fixes
- Differential move-list comparison, 15 positions, HEAD vs current vs python-chess
- Perft, 6 standard positions x 2-3 depths, HEAD vs current: **13/13 identical**
- `bench 8` in the normal optimised build: completes, no crash
- All 5 personality styles produce distinct evaluations on the same position
- Native host end-to-end: `configure` -> `analyse` -> `bestmove` works, Style
  option reaches the engine
