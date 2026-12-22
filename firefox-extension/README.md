# OpenTal Firefox Analysis Extension

A Firefox WebExtension that reads the live Chess.com **or Lichess.org** board,
asks the local OpenTal engine for analysis, and draws the best move and
evaluation on the page. Bot games for offline training are collected separately
from Chess.com's read-only PubAPI.

Status: supported on **Linux and macOS** with the native-host installer and
validation command below. The overlay offers all eight engine personalities
(Tal, Morphy, Capablanca, Fischer, Petrosian, Nimzowitsch, Human, Troll), selectable
MultiPV lines, per-line arrow opacity (also adjustable from the keyboard),
automatic reconnect/retry, and cancelled-request handling.

## Load it

1. Build the engine in the repo root with `make clean && make`.
2. Register the native host: `python3 native-host/install-native-host.py --install`
   (on macOS this writes to `~/Library/Application Support/Mozilla/NativeMessagingHosts/`
   and copies the runtime files to `~/Library/Application Support/OpenTal`;
   on Linux it uses `~/.mozilla/native-messaging-hosts/` and
   `~/.local/share/opental/`). Re-run `--install` after every engine rebuild.
3. Verify the setup: `python3 native-host/install-native-host.py --check`
4. In Firefox, open `about:debugging#/runtime/this-firefox`, choose
   **Load Temporary Add-on**, and select `source/manifest.json`.
5. Open a Chess.com bot game or unrated puzzle. The analysis arrow appears as
   soon as the board is detected. The badge shows `book` for opening-book
   moves or a centipawn/mate score once the engine is searching. Use the gear button to pick a personality, Human strength, Troll talk, search settings, and arrow opacity.

**Lichess.org is supported too** (`https://lichess.org/*`). Same native host,
same overlay. The board is read from Lichess's chessground DOM. **Lichess's
fair-play policy is stricter than Chess.com's — read
`documentation/Lichess-Integration.md` before using it on Lichess.** Short
version: Lichess permits engine assistance in games vs the Lichess AI and
prohibits it in every ongoing game against humans and against Lichess Bot
accounts, and it separately prohibits browser extensions that assist with
playing moves (only CSS tweaks + official APIs are clearly allowed). This
read-only extension makes no moves, but no Lichess equivalent of Chess.com's
"you're free to experiment" carve-out exists; conservative use is the Lichess
analysis board. Technically verified end-to-end on `lichess.org/analysis`.

Temporary add-ons are removed when Firefox closes; this is deliberate while
the project is unfinished.

## Keyboard shortcuts

Active whenever the overlay is up (a board was detected); a small toast over
the board shows the new value. Keys are matched on the physical key
(`event.code`), so layout characters cannot break them, and handled
combinations are consumed — they never reach the site's own handlers (e.g.
Lichess arrow-key navigation). Ctrl/Cmd combinations and keys typed into text
fields are always left alone.

| Keys | Action |
|------|--------|
| `Alt+↑` / `Alt+↓` | Human strength (level) −5 / +5, range 0–100 |
| `Alt+Shift+↑` / `Alt+Shift+↓` | Opacity of the selected arrow line −5 / +5, range 0–100; arrows redraw immediately |
| `Alt+1` / `Alt+2` / `Alt+3` | Choose which PV line the opacity keys edit (default PV1) |

Notes:

- The strength keys drive the same **Human strength** setting as the panel
  slider. It only affects play when the style is *The Human*; the toast says
  so when it does not.
- If the selected line is not currently drawn (Lines below the target), the
  toast reminds you to raise **Lines**; the setting still applies once it is.
- `Alt+←` / `Alt+→` are deliberately unused: Linux Firefox binds them to
  back/forward, so the overlay would silently lose those keys there.

## Decisions made 2026-11-20

| Question | Decision |
|----------|----------|
| First working version | Analysis overlay: best move, evaluation, arrow |
| Engine runtime | Native messaging host launching the existing `opental` binary |
| Training data | Chess.com PubAPI (read-only public REST) |

## Fair-play boundary

Chess.com's Fair Play policy (last updated 2026-03-25) says "All of your moves
must be your own" and bans tools that analyse positions during play — but it
explicitly exempts games against computer bots and unrated puzzles. The help
centre states: "Computer games and unrated puzzles … are the only exceptions
to the rules above. Since these games and puzzles are not rated or against a
real person, you are free to experiment with any tools and learn however you
choose!"

**Chess.com:** use this extension only in bot games or unrated puzzles. It must
never be used in a live game against a human. Sources and exact wording are in
`documentation/Chess-Com-Integration.md`.

**Lichess.org:** Lichess has **no** Chess.com-style carve-out. Engine
assistance is allowed only in games vs the Lichess AI; it is prohibited in
every ongoing game against any human, in correspondence, and against Lichess
Bot accounts, and browser extensions that assist with playing moves are
separately prohibited (custom CSS + official APIs are allowed). This extension
is read-only and makes no moves, but conservative use is the Lichess analysis
board. Full policy quotes and analysis in `documentation/Lichess-Integration.md`.

## Layout

- `documentation/` — decisions, reference-extension analysis, site integration notes
- `source/` — WebExtension code (manifest, content scripts, background, UI)
- `native-host/` — local native-messaging helper and its installer
- `training/` — PubAPI downloader and dataset builder for bot games

## Relationship to the engine

The native host starts the installed `opental` copy with the working directory
set to its runtime directory: the engine resolves its opening book relative to
its cwd (each `Style` uses its own `books/<name>.bin`) and prints a `go to ...`
debug line at startup. UCI options exposed by the current binary: `Style`,
`HumanStrength`, `TrollTalk`, `Hash`, `Threads`, `MultiPV`, `Clear Hash`,
`Ponder`, `UseBook`, `VerboseBook`, `MainBookFile`, `TimeBuffer`, `TalMode`,
`TalRandom`. The engine also reads a custom `troll` command channel
(`troll context|player|gameover ...`) used for game save - see below.

## Game save

The engine archives every game it tracks to `~/.local/share/opental/troll/`
(`games.log`, ~450 bytes each: a start FEN anchor, the moves, and the result;
`OPENTAL_TROLL_DIR` overrides the location). Positions alone cannot tell the
engine what is happening on the page, so the extension feeds it three things
over the host's `troll` channel:

- **context** (`content/game-state.js`) - a chess.com puzzle is tactics, never
  a game, so nothing is tracked or archived while the page is a puzzle; a live
  game is. Lichess gets context detection only.
- **the human's colour** - read from the board bridge, so an archived game is
  recorded from your side (your colour, win/loss as you experienced it).
- **the official result** - resignation (yours or your opponent's), draw,
  timeout, or the banner checkmate, read from the site's own game-over banner.
  This is what keeps a game from being saved as "unknown" when it ends without
  a mate the engine can see. It fires once per game and only on an unambiguous
  signal; if the banner is missed, the game still saves on the next board
  reset or shutdown, just without a result.

Detection is deliberately conservative against a DOM that changes without
notice. To see what it detects on the live page, open the console and run
`OpenTalGameState.detect()` (or read `OpenTalGameState.last`).

A game in progress is also saved when the engine stops: the host asks it to
quit (and its exit hook archives) before killing it, so closing Firefox or
restarting the engine no longer drops the game being played.
