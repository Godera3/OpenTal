"""Rigorous style authenticity measurement.

For each thematic position we:
  1. verify with python-chess that the candidate moves are legal,
  2. ask the engine to score the SACRIFICE and the QUIET alternative,
  3. measure the eval GAP (sacrifice score - quiet score).

A player who likes sacrifices has a SMALL or NEGATIVE gap (the engine does
not mind giving material up). A player who refuses them has a LARGE POSITIVE
gap (the engine considers the sacrifice bad).

Because the same position is scored by every personality, the gap is directly
comparable across styles.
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

    def score_moves(self, fen, moves, movetime=700):
        """Force each move and read the resulting eval from the side to move."""
        out = {}
        board = chess.Board(fen)
        for mv in moves:
            m = chess.Move.from_uci(mv)
            if m not in board.legal_moves:
                out[mv] = None
                continue
            self.send("ucinewgame")
            self.send("position fen " + fen + " moves " + mv)
            self.send(f"go movetime {movetime}")
            best = None
            deadline = time.time() + 30
            while time.time() < deadline:
                line = self.p.stdout.readline()
                if not line:
                    break
                if line.startswith("bestmove"):
                    break
                if line.startswith("info ") and " score " in line:
                    sc = re.search(r"score (cp|mate) (-?\d+)", line)
                    mp = re.search(r"multipv (\d+)", line)
                    if sc and (mp is None or mp.group(1) == "1"):
                        v = int(sc.group(2))
                        if sc.group(1) == "mate":
                            v = 100000 if v > 0 else -100000
                        best = v
            out[mv] = best
        return out

    def quit(self):
        try:
            self.send("quit"); self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


# Theme, FEN, sacrifice move, quiet alternative
CASES = [
    ("Queen sac h7 (Tal-Botvinnik, game 24)",
     "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 0 1",
     "f3h3", "f3g3"),

    ("Knight sac for the king (open game)",
     "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 1",
     "f3g5", "d2d3"),

    ("Knight sac to open the king (Nxd6)",
     "r2q1rk1/pp2bppp/3p4/3n4/2N5/2P1B3/PP2BPPP/R2Q1RK1 w - - 0 1",
     "c4d6", "e3d4"),

    ("Rook sac on the 7th (endgame technique)",
     "6k1/5ppp/8/8/8/8/1R6/5RK1 w - - 0 1",
     "b2b8", "g1g2"),

    ("Rook sac on the back rank (Rxd8)",
     "r4rk1/ppp2ppp/8/8/8/8/PPP2PPP/2KR3R w - - 0 1",
     "d1d8", "h1g1"),

    ("Queen trade to a won minor endgame (Capablanca craft)",
     "3r1k2/4nppp/8/8/3Q4/8/4PPP1/3R1K2 w - - 0 1",
     "d4d8", "f2f3"),

    ("Bishop takes a pawn vs normal development",
     "r1bqk2r/ppp2ppp/2n5/3p4/2B1P3/2N5/PPP2PPP/R1BQK2R w KQkq - 0 1",
     "c4d5", "e1g1"),

    ("Knight grab vs pawn development",
     "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 0 1",
     "c6b8", "g8f6"),

    ("Centralised queen vs quiet king move",
     "4k3/8/8/8/8/8/8/4K2Q w - - 0 1",
     "h1h8", "e1e2"),
]


def main():
    movetime = int(sys.argv[1]) if len(sys.argv) > 1 else 700
    results = {}

    # sanity check the positions first
    print("=== position sanity ===")
    for name, fen, sac, quiet in CASES:
        b = chess.Board(fen)
        ms = chess.Move.from_uci(sac)
        mq = chess.Move.from_uci(quiet)
        ok_s = ms in b.legal_moves
        ok_q = mq in b.legal_moves
        print(f"  {'OK ' if ok_s and ok_q else 'BAD'} {name[:50]:<52} sac={ok_s} quiet={ok_q}")
        results.setdefault("sanity", {})[name] = {"sac_legal": ok_s, "quiet_legal": ok_q}

    for style in STYLES:
        eng = Engine(style)
        results[style] = {}
        for name, fen, sac, quiet in CASES:
            scores = eng.score_moves(fen, [sac, quiet], movetime=movetime)
            s, q = scores.get(sac), scores.get(quiet)
            gap = (s - q) if (s is not None and q is not None) else None
            results[style][name] = {"sac": s, "quiet": q, "gap": gap}
        eng.quit()
        print(f"[{style}] done", flush=True)

    out = {k: v for k, v in results.items() if k != "sanity"}
    json.dump(out, open("/tmp/style_gaps.json", "w"), indent=1)
    print("wrote /tmp/style_gaps.json")


if __name__ == "__main__":
    main()
