#!/usr/bin/env python3
"""Troll personality probe.

Plays real games against the engine through the exact flow the Firefox
native host uses (ucinewgame + bare FEN + go, every single move), plus a
GUI-style run (position startpos + full move list). Checks:

  - the engine survives a superseded search (same position asked twice,
    the first answer never played) without logging a phantom move
  - game tracking sees exactly one move per position change
  - taunts fire on their triggers
  - game boundaries finalize: games.log gains one well-formed line per
    finished game, brain.log gains stats
  - archive size stays sane (a few hundred bytes per game, not megabytes)

Usage: python3 troll_probe.py [path-to-opental]
Exit code 0 = all checks passed.
"""
import os
import re
import select
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chess

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "opental")

MOVETIME_MS = 120
FAILURES = []
TRACE_FILE = os.environ.get("TROLL_PROBE_TRACE", "/tmp/opencode/troll-probe-trace.log")


def check(cond, label):
    status = "PASS" if cond else "FAIL"
    print(f"  [{status}] {label}")
    if not cond:
        FAILURES.append(label)


class Engine:
    """Minimal UCI client: enough for position/go and reading info strings.

    stdout is read with raw os.read() on the fd and lines are assembled by
    hand. Python's text wrapper buffers ahead of the fd, and select() cannot
    see data sitting in that buffer - a bestmove can be "lost" behind a
    select() timeout that way. Raw reads do not have this problem.
    """

    def __init__(self, datadir):
        self.env = dict(os.environ)
        self.env["OPENTAL_TROLL_DIR"] = datadir
        self.p = subprocess.Popen(
            [ENGINE],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
            env=self.env,
            cwd=REPO,
        )
        self.fd = self.p.stdout.fileno()
        self.buf = b""
        self.dead = False
        self.recent = []
        self.last_cmd = ""
        self.taunts = []
        self.errors = []

    def send(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def _readline(self, timeout):
        """One line, or None on timeout/EOF. Never loses buffered data."""
        deadline = time.monotonic() + timeout
        while True:
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line, self.buf = self.buf[:nl], self.buf[nl + 1:]
                return line.decode(errors="replace")
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return None
            r, _, _ = select.select([self.fd], [], [], min(remaining, 0.5))
            if r:
                chunk = os.read(self.fd, 65536)
                if not chunk:
                    self.dead = True  # EOF: engine died
                    return None
                self.buf += chunk

    def _collect(self, line):
        if "[Troll]" in line:
            self.taunts.append(line.split("[Troll]", 1)[1].strip())
        if "illegal move" in line.lower():
            self.errors.append(line)
        if "[TrollDbg]" in line:
            with open(TRACE_FILE, "a") as fh:
                fh.write("ENGINE " + line.split("[TrollDbg]", 1)[1].strip() + "\n")

    def drain(self, timeout=2.0):
        """Read everything available until the deadline; collect taunts."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            line = self._readline(max(0.05, deadline - time.monotonic()))
            if line is None:
                continue
            self._collect(line)

    def handshake(self, style="troll"):
        self.send("uci")
        self.drain(3.0)
        self.send("isready")
        self.drain(2.0)
        self.send(f"setoption name Style value {style}")
        self.drain(1.0)

    def read_bestmove(self, timeout=10.0):
        """Read lines until bestmove; collects taunts on the way."""
        t0 = time.monotonic()
        while True:
            remaining = timeout - (time.monotonic() - t0)
            if remaining <= 0:
                if self.dead:
                    print("  !! engine DIED. last output:")
                    for ln in self.recent[-12:]:
                        print("     ", ln)
                return None
            line = self._readline(min(remaining, 1.0))
            if line is None:
                continue
            self.recent.append(line)
            if len(self.recent) > 40:
                self.recent.pop(0)
            if line.startswith("bestmove"):
                return line.split()[1]
            self._collect(line)

    def ask(self, board, use_history=False, moves=None):
        """Ask the engine to move on board's position. Returns the move."""
        if use_history:
            self.send("position startpos moves " + " ".join(moves))
            self.last_cmd = "position startpos moves " + " ".join(moves)
        else:
            self.send("position fen " + board.fen())
            self.last_cmd = "position fen " + board.fen()
        self.send(f"go movetime {MOVETIME_MS}")
        with open(TRACE_FILE, "a") as fh:
            fh.write(self.last_cmd + "\n")
        best = self.read_bestmove()
        if best is None or best == "(none)":
            print(f"  !! last command sent: {self.last_cmd}")
            raise RuntimeError(f"engine returned no move: {best}")
        with open(TRACE_FILE, "a") as fh:
            fh.write("  -> " + best + "  board_now=" + board.fen() + "\n")
        return chess.Move.from_uci(best)

    def quit(self):
        self.send("quit")
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()
            FAILURES.append("engine did not exit on quit")


def archive_lines(datadir):
    path = os.path.join(datadir, "games.log")
    if not os.path.exists(path):
        return []
    with open(path) as fh:
        return [ln for ln in fh.read().splitlines() if ln.strip()]


def brain_text(datadir):
    path = os.path.join(datadir, "brain.log")
    if not os.path.exists(path):
        return ""
    with open(path) as fh:
        return fh.read()


# G|epoch|side|result|plies|moves|startfen  - startfen anchors mid-game games
GAME_RE = re.compile(r"^G\|(\d+)\|([wbl?])\|([WLDU])\|(\d+)\|(.*?)\|(.*)$")


def check_archive(datadir, label, expect_games=None):
    lines = archive_lines(datadir)
    print(f"  [{ 'PASS' }] {label}: archive has {len(lines)} game(s)")
    total = 0
    for i, ln in enumerate(lines):
        m = GAME_RE.match(ln)
        if not m:
            FAILURES.append(f"{label}: game line {i} malformed: {ln[:80]}")
            continue
        epoch, side, res, plies, moves, startfen = m.groups()
        plies = int(plies)
        toks = moves.split() if moves else []
        check(len(toks) == plies, f"{label}: game {i} ply count matches move list ({plies})")
        check(all(re.fullmatch(r"[a-h][1-8][a-h][1-8][nbrq]?", t) for t in toks),
              f"{label}: game {i} moves are coordinate notation")
        # The start FEN is what makes a mid-game game replayable; it must parse.
        try:
            chess.Board(startfen)
            check(True, f"{label}: game {i} start FEN parses")
        except ValueError:
            check(False, f"{label}: game {i} start FEN invalid: {startfen[:50]}")
        total += len(ln) + 1
    if lines:
        avg = total / len(lines)
        check(avg < 700, f"{label}: average {avg:.0f} bytes/game (< 700)")
    if expect_games is not None:
        check(len(lines) == expect_games, f"{label}: {len(lines)} games archived (expected {expect_games})")
    return lines


def phase_host_flow(datadir):
    """Host flow: ucinewgame + bare FEN every move, engine as Black vs junk White."""
    print("Phase A: host flow (ucinewgame + FEN per move), engine as Black")
    eng = Engine(datadir)
    eng.handshake("troll")
    board = chess.Board()
    junk = ["g2g4", "h2h4", "a2a4", "b2b4", "f2f4", "g1f3"]
    engine_moves = 0
    for ply in range(24):
        if board.is_game_over():
            break
        if board.turn == chess.WHITE:
            mv = None
            for cand in junk:
                m = chess.Move.from_uci(cand)
                if m in board.legal_moves:
                    mv = m
                    break
            if mv is None:
                mv = next(iter(board.legal_moves))
            board.push(mv)
        else:
            eng.send("ucinewgame")           # the host does this every move
            eng.drain(0.5)
            mv = eng.ask(board)
            board.push(mv)
            engine_moves += 1
    check(engine_moves >= 8, f"engine answered {engine_moves} moves (>= 8)")
    check(not eng.errors, f"no illegal-move errors from engine ({eng.errors[:2]})")
    # New game on the board: the boundary must finalize the old game.
    eng.send("ucinewgame")
    eng.drain(0.5)
    board = chess.Board()
    mv = eng.ask(board)                      # engine as White in the new game
    board.push(mv)
    board.push(next(iter(board.legal_moves)))
    eng.ask(board)
    eng.quit()
    check(len(eng.taunts) >= 1, f"taunts fired: {eng.taunts[:3]}")
    lines = check_archive(datadir, "phase A")
    check(len(lines) >= 1, "at least one game archived after boundary + quit")


def phase_rewind(datadir):
    """Superseded search: the answer was never played, position re-asked."""
    print("Phase A2: superseded search (rewind detection)")
    eng = Engine(datadir)
    eng.handshake("troll")
    board = chess.Board("r1bqkbnr/pppppppp/2n5/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2")
    fen_before = board.fen()
    mv1 = eng.ask(board)                     # engine records this move
    # The GUI never played it; it re-asks the same position.
    eng.send("position fen " + fen_before)
    eng.send(f"go movetime {MOVETIME_MS}")
    best2 = eng.read_bestmove()
    check(best2 is not None, "re-asked position returned a move")
    eng.quit()
    lines = check_archive(datadir, "phase A2")
    # The phantom first move must be gone: exactly one game, one ply.
    if lines:
        m = GAME_RE.match(lines[0])
        check(m is not None and int(m.group(4)) == 1,
              f"rewound game archived with 1 ply, not 2 (got {m.group(4) if m else '?'})")
    else:
        check(False, "expected the re-asked game to be archived")


def phase_gui_flow(datadir):
    """GUI flow: position startpos + full move history, engine as White."""
    print("Phase B: GUI flow (startpos + move history), engine as White")
    eng = Engine(datadir)
    eng.handshake("troll")
    board = chess.Board()
    moves = []
    for ply in range(10):
        if board.is_game_over():
            break
        if board.turn == chess.WHITE:
            mv = eng.ask(board, use_history=True, moves=moves)
            board.push(mv)
            moves.append(mv.uci())
        else:
            mv = next(iter(board.legal_moves))
            board.push(mv)
            moves.append(mv.uci())
    eng.quit()
    check_archive(datadir, "phase B", expect_games=1)


def phase_brain(datadir):
    print("Phase C: brain persistence")
    txt = brain_text(datadir)
    check(txt.startswith("v1"), "brain.log has version header")
    check("S|" in txt, "brain.log has stats line")
    check("B|soundness|" in txt and "B|bait_bias|" in txt and "B|deviates_bias|" in txt,
          "brain.log has bias lines")
    m = re.search(r"S\|(\d+)\|(\d+)\|(\d+)\|(\d+)", txt)
    if m:
        g, w, l, u = map(int, m.groups())
        check(g == w + l + u, f"stats consistent: {g} = {w}+{l}+{u}")
    # Second run must load without corrupting anything.
    eng = Engine(datadir)
    eng.handshake("troll")
    board = chess.Board()
    mv = eng.ask(board)
    board.push(mv)
    eng.quit()
    txt2 = brain_text(datadir)
    check(txt2.startswith("v1"), "brain.log still valid after reload")
    check_archive(datadir, "phase C reload", expect_games=2)


def main():
    if not os.path.exists(ENGINE):
        print(f"engine not found: {ENGINE}")
        return 1
    with tempfile.TemporaryDirectory(prefix="troll-probe-") as td:
        phase_host_flow(os.path.join(td, "a"))
        os.makedirs(os.path.join(td, "a"), exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="troll-probe-") as td:
        d = os.path.join(td, "a2")
        os.makedirs(d)
        phase_rewind(d)
    with tempfile.TemporaryDirectory(prefix="troll-probe-") as td:
        d = os.path.join(td, "b")
        os.makedirs(d)
        phase_gui_flow(d)
        phase_brain(d)
    print()
    if FAILURES:
        print(f"{len(FAILURES)} FAILURE(S):")
        for f in FAILURES:
            print(f"  - {f}")
        return 1
    print("ALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())