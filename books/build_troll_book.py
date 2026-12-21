#!/usr/bin/env python3
"""Build troll.bin - OpenTal's dubious repertoire book.

Unlike build_books.py (which mines famous players' PGN collections), the
troll book is curated: a handful of objectively dubious openings, each
replayed on the board. Every position where the Troll is to move becomes a
Polyglot book entry; every position along the seed is checked by an oracle
engine before it is allowed into the book:

    the Troll's eval must stay above FLOOR cp, and no forced mate may appear.

"Full dubious chaos" is the point, but chaos is not suicide - a line that
loses by force inside the book would end games before the personality ever
wakes up, so failing seeds are dropped and reported.

Oracle: STOCKFISH_BINARY (or a stockfish on PATH) if present, otherwise the
opental-v1 baseline binary in the repo root. Depth 14 is plenty to spot
forced losses; this is a gate, not a rating.

Run from anywhere; paths derive from the repo. Output: books/troll.bin
"""
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "testing"))
import chess
import chess.polyglot

OUT = REPO / "books" / "troll.bin"
WEIGHT = 100          # per entry; equal weights, the Troll picks his poison
FLOOR_CP = -650       # dubious is fine, losing by force is not
ORACLE_DEPTH = 14

# name, troll colour, seed moves from the standard start position.
# Black seeds answer 1.e4 / 1.d4; anything else falls through to the engine.
SEEDS = [
    ("grob",      chess.WHITE, "g2g4 d7d5 f1g2"),            # 1.g4 d5 2.Bg2
    ("barnes",    chess.WHITE, "f2f3 e7e5"),                  # 1.f3 e5
    ("danish",    chess.WHITE, "e2e4 e7e5 d2d3 d7d6"),        # Danish Gambit, declined
    ("vienna",    chess.WHITE, "e2e4 e7e5 b1c3 g8f6 f2f4 e5f4"),  # Vienna Gambit, accepted
    ("jerome",    chess.WHITE, "e2e4 e7e5 f1c4 b8c6 g1f3 g8f6 f3g5"),  # Jerome Gambit
    ("g5-vs-e4",  chess.BLACK, "e2e4 g7g5"),                  # 1...g5, Grob reversed
    ("f5-vs-e4",  chess.BLACK, "e2e4 f7f5"),                  # 1...f5, From's Defence
    ("englund",   chess.BLACK, "d2d4 e7e5"),                  # Englund Gambit
]

PROMO = {chess.KNIGHT: 1, chess.BISHOP: 2, chess.ROOK: 3, chess.QUEEN: 4}


def polyglot_move(board, move):
    frm, to = move.from_square, move.to_square
    if board.is_castling(move):
        # Polyglot encodes castling as the king capturing its own rook.
        to = {chess.G1: chess.H1, chess.C1: chess.A1,
              chess.G8: chess.H8, chess.C8: chess.A8}[to]
    promo = PROMO.get(move.promotion, 0) if move.promotion else 0
    return (promo << 12) | (frm << 6) | to


def find_oracle():
    env = os.environ.get("STOCKFISH_BINARY") or shutil.which("stockfish")
    if env:
        return env, "stockfish"
    v1 = REPO / "opental-v1"
    if v1.exists():
        return str(v1), "opental-v1"
    sys.exit("no oracle engine: set STOCKFISH_BINARY or keep opental-v1 in the repo root")


class Oracle:
    """Persistent UCI engine; returns the side-to-move's eval at a depth.

    stdout is read with raw os.read() on the fd: select() cannot see data
    sitting in Python's text-wrapper buffer, and a readyok or bestmove
    hidden behind a select() timeout looks exactly like a dead engine.
    """

    SCORE_RE = re.compile(r"info depth (\d+) .*score (cp|mate) (-?\d+)")

    def __init__(self, path, name):
        import select
        self.name = name
        self.select = select
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.fd = self.p.stdout.fileno()
        self.buf = b""
        self.p.stdin.write("uci\nisready\n")
        self.p.stdin.flush()
        self._until("readyok")
        # The oracle must search every position, never answer from a book -
        # v1 loads Tal's games by default and would skip the search entirely.
        self.p.stdin.write("setoption name UseBook value false\nisready\n")
        self.p.stdin.flush()
        self._until("readyok")

    def _line(self, timeout):
        import time
        deadline = time.time() + timeout
        while True:
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line, self.buf = self.buf[:nl], self.buf[nl + 1:]
                return line.decode(errors="replace")
            rem = deadline - time.time()
            if rem <= 0:
                return None
            r, _, _ = self.select.select([self.fd], [], [], min(rem, 0.5))
            if r:
                chunk = os.read(self.fd, 65536)
                if not chunk:
                    raise RuntimeError(f"{self.name} died")
                self.buf += chunk

    def _until(self, token, timeout=120):
        import time
        t0 = time.time()
        while time.time() - t0 < timeout:
            line = self._line(min(5.0, timeout - (time.time() - t0)))
            if line is None:
                continue
            if token in line:
                return line
        raise RuntimeError(f"{self.name}: timeout waiting for {token}")

    def eval_cp(self, fen, side):
        """Eval in cp from `side`'s point of view (positive = good for side)."""
        self.p.stdin.write(f"position fen {fen}\ngo depth {ORACLE_DEPTH}\n")
        self.p.stdin.flush()
        last = None
        while True:
            line = self._line(120)
            if line is None:
                break
            m = self.SCORE_RE.search(line)
            if m and int(m.group(1)) >= ORACLE_DEPTH - 1:
                kind, val = m.group(2), int(m.group(3))
                last = val if kind == "cp" else (30000 if val > 0 else -30000)
            if line.startswith("bestmove"):
                break
        if last is None:
            raise RuntimeError(f"{self.name}: no eval for {fen}")
        turn = chess.Board(fen).turn
        return last if turn == side else -last

    def close(self):
        try:
            self.p.stdin.write("quit\n")
            self.p.wait(timeout=5)
        except Exception:
            self.p.kill()


def main():
    oracle_path, oracle_name = find_oracle()
    print(f"oracle: {oracle_name} ({oracle_path}), depth {ORACLE_DEPTH}, floor {FLOOR_CP} cp")
    oracle = Oracle(oracle_path, oracle_name)

    entries = []          # (key, move, weight)
    verified = {}         # fen -> Troll eval, so shared positions cost one query
    dropped = []

    for name, side, moves in SEEDS:
        board = chess.Board()
        seed_entries = []   # merged into the book only if the seed survives
        seed_ok = True
        plies = moves.split()
        for ply, uci in enumerate(plies):
            move = chess.Move.from_uci(uci)
            if move not in board.legal_moves:
                print(f"  {name}: ILLEGAL seed move {uci} - seed dropped")
                seed_ok = False
                break
            # Position before the move: verify it, and if the Troll is to
            # move, it becomes a book entry.
            fen = board.fen()
            if fen not in verified:
                ev = oracle.eval_cp(fen, side)
                verified[fen] = ev
                ok = ev > FLOOR_CP and abs(ev) < 29000
                tag = "ok " if ok else "DROP"
                print(f"  {name}: ply {ply:2d} eval {ev:+6d} cp  {tag}  {fen}")
                if not ok:
                    seed_ok = False
            if not seed_ok:
                break
            if board.turn == side:
                seed_entries.append((chess.polyglot.zobrist_hash(board),
                                     polyglot_move(board, move)))
            board.push(move)
        # Verify the position the seed ends in too (the engine takes over here).
        if seed_ok:
            fen = board.fen()
            if fen not in verified:
                ev = oracle.eval_cp(fen, side)
                verified[fen] = ev
                ok = ev > FLOOR_CP and abs(ev) < 29000
                tag = "ok " if ok else "DROP"
                print(f"  {name}: end  eval {ev:+6d} cp  {tag}  {fen}")
                if not ok:
                    seed_ok = False
        if not seed_ok:
            dropped.append(name)
        else:
            entries.extend(seed_entries)
            print(f"  {name}: kept ({len(seed_entries)} entries)")

    oracle.close()

    # Deduplicate identical (key, move) pairs, keep weights summed per key+move.
    seen = {}
    for key, move in entries:
        seen[(key, move)] = seen.get((key, move), 0) + WEIGHT
    out = sorted((k, m, min(w, 65535)) for (k, m), w in seen.items())
    with open(OUT, "wb") as fh:
        for key, move, weight in out:
            fh.write(struct.pack(">QHHI", key, move, weight, 0))

    print(f"\n{len(out)} entries -> {OUT}")
    if dropped:
        print(f"dropped seeds: {', '.join(dropped)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())