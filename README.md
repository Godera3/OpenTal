# OpenTal 2.0 - Tal Style Edition

> The current build is v2.0. The original v1.1 "Pure Mikhail Tal Edition" is
> kept intact as `opental-v1`, on branch `main` and at tag `v1.1-baseline`.
> See `VERSION_HISTORY.md` for what changed and why.

## Attribution

**This is NOT my original engine.** This project is based on:
- **Rodent** (by Pawel Koziol, 2011-2017)
- Originally derived from **Sungorus 1.4** (by Pablo Vazquez, 2009-2011)

I (the uploader) used the Rodent engine as a base and refined/tuned it to play in the style of Mikhail Tal ("The Wizard of Riga"). All credit for the original engine goes to Pawel Koziol and Pablo Vazquez.

## "You must take the sacrifice - it's not a gift!" - Mikhail Tal

OpenTal is a UCI-compatible chess engine. Its default personality is Mikhail Tal, the 8th World Chess Champion known as "The Wizard of Riga"; six further selectable personalities are included (see [Personalities](#personalities)).

## Features

- **Eight personalities**: Tal (default), Morphy, Capablanca, Fischer, Petrosian, Nimzowitsch, "The Human", and the "Troll" — chosen with the `Style` UCI option
- **Per-player opening books**: each classical personality opens from its own `books/<name>.bin` Polyglot collection; Tal also keeps his annotated `ph-tal2.bin`
- **Pure Tal Style**: the default sacrifices material for initiative, chaotic positions, relentless king attacks
- **Aggressive Evaluation**: ignores material disadvantage when attacking
- **Human mode**: difficulty-aware `HumanStrength` (0-100), a human-plausible clock, and a fresh repertoire every game
- **Troll mode**: sound engine, malicious preferences — baits you, refuses to simplify, opens with the Grob, learns your habits mid-game, taunts your blunders, and remembers which openings lost (see `sources/src/troll.cpp`)
- **Troll game save**: archives every tracked game (~450 bytes: start-FEN anchor, moves, result) to `~/.local/share/opental/troll/`, retires opening lines that lose too often, and takes puzzle/context/player/result cues from the Firefox extension over a custom `troll` command channel so games are saved correctly even when they end by resignation or draw
- **UCI Compatible**: works with UCI chess GUIs such as Cute Chess
- **Firefox extension**: a board-analysis overlay for Chess.com bot games/unrated puzzles and Lichess (see `firefox-extension/`)

## Engine Parameters

Key options (the full list is in [UCI Options](#uci-options)):

- `Style`: personality — `tal` (default), `morphy`, `capablanca`, `fischer`, `petrosian`, `nimzowitsch`, `human`, `troll`
- `HumanStrength`: 0-100 (default 70) — affects the `human` personality only
- `TrollTalk`: true (default) — taunts on triggers; affects the `troll` personality only
- `UseBook`: true (default) — opening book; each style uses its own book
- `Threads`: 1-8 (default 1)
- `Hash`: 1-4096 MB (default 128)

## Supported platforms

The OpenTal engine, Firefox extension, and native messaging host support **Linux
and macOS**. macOS builds work on Apple Silicon and Intel; the native-host
installer selects the correct Firefox manifest and per-user runtime locations
on each platform. Analysis lifecycle and search-cancellation fixes, including
removal of idle-stop search delays, are shared by both platforms.

## Compilation (Linux)

```bash
cd /path/to/OpenTal
make clean && make
```

The compiled engine will be `opental` in the project root.

## Compilation (macOS)

macOS is supported on both Apple Silicon and Intel with the Xcode command line tools
(`g++`/`clang++` and `make`; no admin access or extra packages are required by the engine):

```bash
cd /path/to/OpenTal
make clean && make
./opental
```

For a portable Apple Silicon build, use `make PORTABLE=1`; the Makefile avoids x86-only
`-march` flags on `arm64`. After rebuilding, re-run
`python3 firefox-extension/native-host/install-native-host.py --install` so Firefox
uses the new binary instead of the previously installed copy.

## Personalities

Select with the `Style` UCI option (or the overlay's Style dropdown):

| Style | Description |
|-------|-------------|
| `tal` (default) | Gives up material for the attack, picks the wildest line, never plays safe |
| `morphy` | Gambits and open centers, develops at full speed, attacks with every piece |
| `capablanca` | Avoids chaos, trades down, wins quiet endgames from tiny edges |
| `fischer` | 1.e4 and the sharpest main lines, calculates concretely, fights to the last pawn |
| `petrosian` | Kills your counterplay before it starts, defends coldly, strikes only when safe |
| `nimzowitsch` | Hypermodern: blockades your pawns, controls the center from afar, attacks only once you are tied up |
| `human` | Club-night intuition: small mistakes, mood swings, a human clock, and a new repertoire every game |
| `troll` | Sound engine with malicious preferences: baits, never simplifies, opens with the Grob/Danish/Jerome, learns your habits, taunts your blunders |

Each classical personality opens from its own Polyglot book (`books/<name>.bin`), `human` samples a repertoire per game, and `troll` opens from `books/troll.bin` — a curated dubious repertoire (Grob, Barnes, Danish, Vienna, Jerome, 1...g5, 1...f5, Englund), every line oracle-verified so the book is chaotic without being suicide (`books/build_troll_book.py`). `STYLE-ANALYSIS.md` documents how the styles were measured.

## Playing Style (default: Tal)

The default `tal` personality embodies Mikhail Tal's famous style:

- **Sacrifice-happy**: Will gladly give up material for attacking chances
- **King hunter**: Pieces aggressively target the enemy king
- **Pawn storms**: Relentless pawn advances against enemy king
- **Forward pieces**: Knights, bishops, rooks push forward
- **Ignore safety**: Own king safety is secondary to attack
- **Chaos creator**: Creates messy, tactical positions!

## UCI Options

| Option | Default | Range | Description |
|--------|---------|-------|-------------|
| `Style` | tal | tal / morphy / capablanca / fischer / petrosian / nimzowitsch / human / troll | Personality; also selects that player's opening book |
| `HumanStrength` | 70 | 0-100 | Strength for the `human` personality only |
| `TrollTalk` | true | — | Taunt on triggers (bait taken, blunder, flashy move, game end); `troll` personality only |
| `Hash` | 128 | 1-4096 | Hash table size in MB |
| `Threads` | 1 | 1-8 | Number of search threads |
| `MultiPV` | 1 | 1-12 | Principal variations to search |
| `UseBook` | true | — | Use the opening book |
| `VerboseBook` | false | — | Print book move choices |
| `MainBookFile` | ph-tal2.bin | — | Opening book file (overridden per style) |
| `TimeBuffer` | 50 | 0-1000 | Milliseconds shaved off the clock |
| `Ponder` | true | — | Ponder while the opponent thinks |
| `TalMode` | true | — | Pure Mikhail Tal style (always ON in this edition) |
| `TalRandom` | false | — | Bounded random jitter to root moves (unpredictable play) |
| `Clear Hash` | — | — | Button: clear the hash table |

## Example Games

The engine loves sacrificial attacks like:

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 6. Re1 b5 7. Bb3 d6 8. c3 O-O 9. h3 Na5 10. Bc2 c5 11. d4 Qc7 12. Nbd2 Bd7 13. Nf1 cxd4 14. cxd4 exd4 15. Nxd4 Nc6 16. Be3 Nxd4 17. Bxd4 d5!? 18. exd5 Nxd5 19. Bxh7+! Kxh7 20. Qh5+ Kg8 21. Bxg6 fxg6 22. Qxg6+ Kh8 23. Qh6+ Kg8 24. Qg6+ Kh8 25. Qh6+ = (Draw by repetition, but Tal would play for mate!)

## Building on Windows

```cmd
g++ -std=c++14 -O3 -DUSE_THREADS -o opental sources/src/*.cpp -lpthread
```

## License

GNU General Public License v3 - See LICENSE file for details.

Original Rodent engine: Copyright (C) 2011-2017 Pawel Koziol
Original Sungorus engine: Copyright (C) 2009-2011 Pablo Vazquez

"Pure Mikhail Tal" modifications: Refined by uploader (2026).

## Enjoy the chaos!

*"The move is there, whether you like it or not."* - Mikhail Tal
