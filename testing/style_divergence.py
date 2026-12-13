"""Decisive style-difference test.

Two questions:
  1. Do the personalities evaluate the SAME position differently?
     (If the eval is identical, the styles are cosmetic.)
  2. Do they actually CHOOSE different moves?
     (If they always pick the same move, the styles are cosmetic.)

We use a set of positions that are tactically/materially balanced, so the
eval differences and the chosen moves reflect the personality, not the
position.
"""

import json
import os
import re
import subprocess
import sys
import time
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chess

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(REPO, "opental")
BOOK = os.path.join(REPO, "books", "ph-tal2.bin")
STYLES = ["tal", "morphy", "capablanca", "fischer", "petrosian"]

# Balanced positions where several moves are close in value - exactly where
# a personality difference shows up.
POSITIONS = [
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 0 1",
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 1",
    "r2q1rk1/pp2bppp/3p4/3n4/2N5/2P1B3/PP2BPPP/R2Q1RK1 w - - 0 1",
    "6k1/5ppp/8/8/8/8/1R6/5RK1 w - - 0 1",
    "r4rk1/ppp2ppp/8/8/8/8/PPP2PPP/2KR3R w - - 0 1",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
    "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    "4k3/8/8/8/8/8/4P3/4K3 w - - 0 1",
    "r1bq1rk1/pp2ppbp/2np1np1/8/2BNP3/2N1B3/PPP2PPP/R2Q1RK1 w - - 0 10",
    "r2q1rk1/pp1nbppp/2p1pn2/3p4/2PP4/2N1PN2/PPQ1BPPP/R1B2RK1 w - - 0 10",
    "r1b1k2r/ppppnppp/2n2q2/2b5/3NP3/2P1B3/PP3PPP/RN1QK2R w KQkq - 0 1",
    "2rq1rk1/pp1bppbp/2np1np1/8/2N1P3/2NPB3/PP3PPP/R1BQ1RK1 w - - 0 1",
]


class Engine:
    def __init__(self, style):
        self.p = subprocess.Popen(
            [ENGINE], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.send("uci"); self.read_until("uciok")
        self.send(f"setoption name MainBookFile value {BOOK}")
        self.send(f"setoption name Style value {style}")
        self.send("setoption name Hash value 32")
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

    def eval_and_move(self, fen, movetime=600):
        self.send("ucinewgame")
        self.send("position fen " + fen)
        self.send(f"go movetime {movetime}")
        score = None
        best = None
        deadline = time.time() + 30
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            if line.startswith("bestmove"):
                best = line.split()[1]
                break
            if line.startswith("info ") and " score " in line:
                sc = re.search(r"score (cp|mate) (-?\d+)", line)
                mp = re.search(r"multipv (\d+)", line)
                if sc and (mp is None or mp.group(1) == "1"):
                    v = int(sc.group(2))
                    if sc.group(1) == "mate":
                        v = 100000 if v > 0 else -100000
                    score = v
        return score, best

    def quit(self):
        try:
            self.send("quit"); self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


def main():
    movetime = int(sys.argv[1]) if len(sys.argv) > 1 else 600
    out = {}
    for style in STYLES:
        eng = Engine(style)
        out[style] = {}
        for fen in POSITIONS:
            s, m = eng.eval_and_move(fen, movetime)
            out[style][fen] = {"score": s, "move": m}
        eng.quit()
        print(f"[{style}] done", flush=True)
    json.dump(out, open("/tmp/style_divergence.json", "w"), indent=1)
    print("wrote /tmp/style_divergence.json")


if __name__ == "__main__":
    main()
