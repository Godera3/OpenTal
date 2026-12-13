"""Tactical style fingerprint test.

Each position has a set of candidate moves with a clear thematic meaning.
We check which move each personality actually prefers.

  SACRIFICE  - a move that gives up material for a dangerous attack
               (Tal: should love it; Capablanca/Petrosian: should refuse)
  QUIET      - a safe, consolidating move
               (Petrosian/Capablanca: should prefer it; Tal: should not)
  SACRIFICE vs QUIET on the same position is the sharpest test.
"""

import json
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chess

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(REPO, "opental")
BOOK = os.path.join(REPO, "books", "ph-tal2.bin")
STYLES = ["tal", "morphy", "capablanca", "fischer", "petrosian"]


class Engine:
    def __init__(self, style):
        self.p = subprocess.Popen(
            [ENGINE], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.send("uci"); self.read_until("uciok")
        self.send(f"setoption name MainBookFile value {BOOK}")
        self.send(f"setoption name Style value {style}")
        self.send("setoption name Hash value 32")
        self.send("setoption name MultiPV value 4")
        self.send("isready"); self.read_until("readyok")

    def send(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush()

    def read_until(self, token, timeout=30):
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            if token in line:
                return line
        return ""

    def analyse(self, fen, movetime=400, multipv=4):
        """Return [(move, score_cp), ...] for the position."""
        self.send("ucinewgame")
        self.send("position fen " + fen)
        self.send(f"go movetime {movetime}")
        lines = {}
        deadline = time.time() + 30
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            if line.startswith("bestmove"):
                break
            if line.startswith("info ") and " score " in line:
                mv = re.search(r"\bpv ([a-h][1-8][a-h][1-8][qrbn]?)", line)
                sc = re.search(r"score (cp|mate) (-?\d+)", line)
                mp = re.search(r"multipv (\d+)", line)
                if mv and sc:
                    idx = int(mp.group(1)) if mp else 1
                    val = int(sc.group(2))
                    if sc.group(1) == "mate":
                        val = 100000 if val > 0 else -100000
                    lines[idx] = (mv.group(1), val)
        return [lines[k] for k in sorted(lines)]

    def quit(self):
        try:
            self.send("quit"); self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


# Each test: name, fen, {move: label}
TESTS = [
    {
        "name": "Knight sacrifice for the king (Tal's signature)",
        "fen": "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 1",
        "moves": {"f3g5": "sac Ng5 (opens f-file for the queen)", "d2d3": "quiet consolidation"},
    },
    {
        "name": "Bishop sack on h7 (the classic Tal/Morphy sacrifice)",
        "fen": "r1bqk2r/ppp2ppp/2n5/3p4/2B1P3/2N5/PPP2PPP/R1BQK2R w KQkq - 0 1",
        "moves": {"c4f7": "sac Bxf7+", "e1g1": "quiet castle"},
    },
    {
        "name": "Queen sacrifice on h7 (Tal's most famous)",
        "fen": "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 0 1",
        "moves": {"f3h3": "sac Qh3+ (Tal vs Botvinnik 24th)", "f3g3": "quiet retreat"},
    },
    {
        "name": "Rook sacrifice on the 7th (endgame technique)",
        "fen": "6k1/5ppp/8/8/8/8/1R6/5RK1 w - - 0 1",
        "moves": {"b2b8": "sac Rb8+", "g1g2": "quiet king move"},
    },
    {
        "name": "Knight outpost sacrifice to open the king",
        "fen": "r2q1rk1/pp2bppp/3p4/3n4/2N5/2P1B3/PP2BPPP/R2Q1RK1 w - - 0 1",
        "moves": {"c4d6": "sac Nxd6", "e3d4": "quiet retreat"},
    },
    {
        "name": "Exchange down to a winning endgame (Capablanca's craft)",
        "fen": "3r1k2/4nppp/8/8/3Q4/8/4PPP1/3R1K2 w - - 0 1",
        "moves": {"d1d8": "trade the rook (simplify)", "f2f3": "quiet pawn move"},
    },
    {
        "name": "Prevent the opponent's pawn advance (prophylaxis)",
        "fen": "2r3k1/pp3ppp/8/8/3P4/8/PP3PPP/2R3K1 w - - 0 1",
        "moves": {"c1c8": "block/prevent on c8", "g1h1": "quiet king shuffle"},
    },
    {
        "name": "Knight vs Bishop endgame (Petrosian's technique)",
        "fen": "8/8/4k3/8/8/4K3/4B3/8 w - - 0 1",
        "moves": {"e2d3": "centralize the bishop", "e3d4": "king centralization"},
    },
]


def main():
    movetime = int(sys.argv[1]) if len(sys.argv) > 1 else 400
    out = {}
    for style in STYLES:
        eng = Engine(style)
        out[style] = {}
        for t in TESTS:
            board = chess.Board(t["fen"])
            lines = eng.analyse(t["fen"], movetime=movetime)
            top = lines[0][0] if lines else None
            out[style][t["name"]] = {
                "top": top,
                "lines": lines[:4],
                "picked_label": next((lab for mv, lab in t["moves"].items() if mv == top), "other"),
            }
            # score of each candidate move
            for mv in t["moves"]:
                for m2, sc in lines:
                    if m2 == mv:
                        out[style][t["name"]][f"score_{mv}"] = sc
        eng.quit()
        print(f"[{style}] done", flush=True)
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
