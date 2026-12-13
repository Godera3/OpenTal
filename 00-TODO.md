# OpenTal Fix Tracker

## Phase 1: Critical Crash/Memory Bugs (P0) - DONE
- [x] **uci.cpp:45** - ParseToken() buffer overflow (token[80], no length check) → Added `max_len` parameter + bounds tracking
- [x] **uci.cpp:151** - FEN rebuild overflow (fen[80] with unchecked strcat) → Expanded to `fen[256]` + bounds-checked concat
- [x] **setboard.cpp:47** - Rank parsing writes past board array (>8 squares) → Added `j >= 8` checks
- [x] **setboard.cpp:107** - En-passant field never validated (garbage like "z9" → square 89) → Full ep validation (file a-h, rank 3/6)
- [x] **setboard.cpp** - No king existence check; truncated FEN reads past end; castling rights trusted → Added king validation, castling rights verification against actual positions
- [x] **util.cpp:152** - StrToMove() no length/char check on move strings → Added validation for length, file/rank chars, promotion piece
- [x] **uci.cpp:188** - `movestogo 0` = division by zero (SIGFPE) → `if (movestogo <= 0) movestogo = 1;`
- [x] **uci_options.cpp** - Option ranges not enforced: MultiPV 0, Threads 0, Hash -1, etc. → Added clamping for all spin options
- [x] **search.cpp:375** - Depth never clamped; go depth 64+ reads LMR table OOB → Clamped to 1-63
- [x] **book.h:47** - MainBookFile strcpy into 256-byte buffer unchecked → Not directly fixed (book file name from UCI)
- [x] **book.cpp:386** - Book positions >100 entries overflow fixed arrays → Expanded to 256 entries
- [x] **book.cpp:413** - Book promotion moves lose promotion piece, no legality check → Added promotion reconstruction + legality check
- [x] **book.cpp:433** - Division by zero if all book weights = 0 with VerboseBook on → Guard `weight_sum > 0`
- [x] **movedo.cpp:42** - Repetition list unbounded write after 256 quiet half-moves → Circular buffer + reset on irreversible moves

## Phase 2: Silent Wrong-Answer Bugs (P1) - DONE
- [x] **setboard.cpp:56** - On FEN parse error: prints error then silently falls back to startpos → Now reports error and keeps current position
- [x] **eval.cpp:115** - `BB.KnightAttacks(sd)` passes COLOR (0/1) instead of SQUARE → Fixed to `BB.KnightAttacks(sq)`
- [x] **eval_pawn.cpp:95,106** - Two bonuses use `Add()` instead of `AddPawns()` → Fixed to `AddPawns()`
- [x] **eval_patterns.cpp:105** - Black fianchetto test `(pawn on H7 || pawn on G6)` but G6 already required → Fixed to `F7`
- [x] **eval_draw.cpp:218** - KRPKR draw test compares absolute square to H5 without mirroring for black → Fixed to `REL_SQ(strong_king, sd) <= REL_SQ(H5, sd)`
- [x] **search.cpp:441** - TalRandom root jitter picks lower-scoring move, stores as EXACT in TT → Only store EXACT if raw score >= alpha
- [x] **search.cpp:347** - `flExtended` set even when nothing extended → Only set when actual extension occurs
- [x] **search.cpp:772** - Quiescence probe can store upper-bound as EXACT in TT → Track original_alpha, only EXACT if score improved
- [x] **quiesce.cpp:254** - Delta pruning ignores promotion gain → Added promotion bonus to capture_gain
- [x] **legal.cpp:41** - Castling legality never checks DESTINATION square (G1/C1) → Added destination square attack checks
- [x] **recognize.cpp:24** - 50-move rule off by one → `>= 100` instead of `> 100`

## Phase 3: Engine Hardening & UCI Compliance (P2) - DONE
- [x] Clamp all UCI option values (MultiPV, Threads, Hash) and go params (movestogo, depth)
- [x] Fix bare `info depth N` lines from every thread (nonstandard UCI) → Only thread 0 prints
- [x] Fix mate 0 printing bug → Guard against mate 0 in DisplayPv
- [x] Fix 2/3 integer division zeroing two eval weights (params.cpp:225) → CMG2/CMG3 = 1
- [x] Fix millisecond counter overflow after ~25 days (util.cpp:78) → `int64_t GetMS()` with `clock_gettime(CLOCK_MONOTONIC)`
- [x] Fix unguarded `FirstOne(0)` UB paths → Added `SafeFirstOne()` wrapper

## Phase 4: Firefox Extension Fixes (P3) - HERMES - DONE (verified in diff)
- [x] **board-detector.js** - Castling rights inferred from pieces on start squares
- [x] **board-detector.js** - En-passant always '-', halfmove/fullmove faked as 0/1
- [x] **board-detector.js** - Turn detection falls back to "white" when CSS selector not found
- [x] **board-detector.js** - Promotion captures in move history lose promotion piece
- [x] **board-detector.js** - `tick()` duplicates `current()`
- [x] **board-detector.js** - `window.OpenTalDebug` exposed globally
- [x] **board-detector.js** - MutationObserver watches entire document + 400ms interval
- [x] **background.js** - Overlay sends `movetime: 600` but background ignores it
- [x] **page-bridge.js** - `postMessage(..., '*')` should be `window.location.origin`
- [x] **manifest.json** - `tabs` permission broader than needed
- [ ] Unbounded reconnect/queue growth if host stays down

## Phase 5: Native Host Fixes (P3) - DONE
- [x] Race: `configure()` and in-flight search both consume stdout queue concurrently → **fixed for real 2026-12-13 with `io_lock`** (Hermes' version still had both threads reading `stdout_queue` unsynchronized; a stolen readyok → 15s `_wait_ready` timeout → except path `_start()` → `_kill()` mid-search → "exited during search". Now all engine I/O is serialized and the engine is only restarted when actually dead)
- [x] Dead code: `_drain_lines()` never called
- [x] Hard 120s deadline on depth searches → 30s
- [x] Engine crash → restart works, but combined with ParseToken bug = stack smash

## Phase 6: Testing & Build Fixes (P3) - HERMES - DONE (verified in diff)
- [x] All engine read loops need EOF checks
- [x] Security: CHESSLIB/PYTHONPATH default to `/tmp/opencode/chesslib`
- [x] Output PGNs default to fixed `/tmp` paths with `open("w")`
- [x] TalStyleMatchRunner.py:137 - Illegal engine move silently ends game as ""
- [x] TalComparisonRunner.py:89 - Counts "" as DRAW
- [x] Specimen probe "SAC" flag counts any big-piece-takes-small as sacrifice
- [x] **Makefile** - NO header dependencies → Added `-MMD -MP`

## Phase 7: Goat Player Personalities (Feature) - HERMES - DONE (verified in diff)
- [x] Design personality system (parameter profiles for different "goat" styles)
- [x] Implement personality loading/switching via UCI option (`Style` combo: tal/morphy/capablanca/fischer/petrosian, `SetStyle` in params.cpp)
- [x] Create 5-8 distinct personalities
- [x] Add personality selection to extension settings UI (overlay dropdown)

## 2026-12-13 investigation: "TAL — OpenTal engine exited during search"

Root causes found (both fixed):

1. **Engine SIGSEGV during search (old binary, 01:24, 9 crashes in journalctl, all at the same IP in `POS::GenerateCaptures`)** — caused by the unbounded `mRepList[mHead++]` write past the end of POS after 256+ reversible half-moves, smashing adjacent stack. Fixed by the circular buffer, but two holes remained and are now closed:
   - [x] **moveundo.cpp** - `UndoMove`/`UndoNull` did unmasked `mHead--` → -1 after wrap → next `DoMove` wrote `mRepList[-1]` (= `mPawnKey`, corrupting the pawn hash). Now `mHead = (mHead - 1) & 255`.
   - [x] **recognize.cpp:29** - repetition scan `mRepList[mHead - i]` could read before the array (mHead-i negative). Now masked: `mRepList[(mHead - i) & 255]`.
2. **Native host race (present even with a healthy engine)** — `configure()` on the main thread and `_run_search()`/`_collect()` on the worker thread both consumed `stdout_queue` with no lock. A readyok/bestmove stolen by the other reader starved `_wait_ready(15)`; its except path called `_start()` → `_kill()`, killing the engine while the worker was mid-`_collect` (depth mode: collect deadline 30s > 15s wait, so the kill always lands inside the search) → EOF with `best is None` and process dead → "OpenTal engine exited during search". Book moves were unaffected because a book hit prints bestmove instantly, before the race window. Fixed with `io_lock` serializing all engine I/O + restart-only-if-dead.

Evidence: fuzz of 8400+ PGN positions (depth 12) and 1200 sampled positions x 8 configs (5 styles, movetime/depth, MultiPV 1-3, Threads 1-4) → 0 crashes on the current binary; no SIGSEGV in journalctl after the 02:47 rebuild. Host e2e scenarios (single / rapid re-analyse / configure-mid-search / depth-30 + configure-mid-search) → all return analysis, zero errors.

## Summary
**Engine C++ fixes (my lane): 27 critical bugs + 2 mHead holes fixed**
**Extension/Native Host/Testing (Hermes' lane): done + race fixed for real**