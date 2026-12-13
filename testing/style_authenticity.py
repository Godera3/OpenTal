"""Style authenticity analysis for OpenTal.

Plays real games with each personality and measures the playing traits that
define the historical player. Uses python-chess for the ground-truth
bookkeeping and the OpenTal binary for the moves.

Metrics measured:
  SACRIFICE   - moves that give up material for attack (static exchange loss)
  KING_ATTACK - moves that bring a piece closer to the enemy king / open lines
  PROPHYLAXIS - moves that deny the opponent a threat (control key squares,
                stop a pawn advance, trade pieces to kill a plan)
  QUIET_TRADE - voluntary exchanges (simplification)
  DEVELOPMENT - how fast pieces get developed in the opening
  KING_SAFETY - castles early, keeps the king safe
  MATERIAL    - material traded away / material left on the board
  COMPLEXITY - prefers positions with many pieces (Tal) vs few (Capablanca)
"""

import json
import os
import re
import subprocess
import sys
import time
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chess

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(REPO, "opental")
BOOK = os.path.join(REPO, "books", "ph-tal2.bin")

STYLES = ["tal", "morphy", "capablanca", "fischer", "petrosian"]


class Engine:
    def __init__(self, style):
        self.p = subprocess.Popen(
            [ENGINE],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.send("uci")
        self.read_until("uciok")
        self.send(f"setoption name MainBookFile value {BOOK}")
        self.send("setoption name Style value {style}")
        self.send("setoption name Hash value 32")
        self.send("isready")
        self.read_until("readyok")

    def send(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def read_until(self, token, timeout=30):
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            if token in line:
                return line
        return ""

    def best_move(self, board, movetime=120):
        self.send("ucinewgame")
        self.send("position fen " + board.fen())
        self.send(f"go movetime {movetime}")
        deadline = time.time() + 30
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            if line.startswith("bestmove"):
                mv = line.split()[1]
                if mv in ("(none)", "0000"):
                    return None
                return chess.Move.from_uci(mv)
        return None

    def quit(self):
        try:
            self.send("quit")
            self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


# --------------------------------------------------------------- measurements
PIECE_VALUE = {chess.PAWN: 100, chess.KNIGHT: 320, chess.BISHOP: 330,
               chess.ROOK: 500, chess.QUEEN: 900, chess.KING: 0}


def static_exchange_loss(board, move):
    """Rough SEE: positive = the mover wins material, negative = sacrifice."""
    if not board.is_capture(move):
        # non-capture: is the moved piece defended?
        piece = board.piece_at(move.from_square)
        if piece is None:
            return 0
        # count attackers of the destination after the move
        b2 = board.copy(stack=False)
        b2.push(move)
        target = move.to_square
        attackers = b2.attackers(not b2.turn, target)
        if not attackers:
            return 0
        # cheapest attacker vs our piece value
        vals = sorted(PIECE_VALUE[b2.piece_at(s).piece_type] for s in attackers)
        return -vals[0] if vals[0] < PIECE_VALUE[piece.piece_type] else 0
    # capture: value of captured piece vs value of moving piece
    captured = board.piece_at(move.to_square)
    moving = board.piece_at(move.from_square)
    if captured is None or moving is None:
        return 0
    return PIECE_VALUE[captured.piece_type] - PIECE_VALUE[moving.piece_type]


def king_attack_delta(board, move):
    """Does the move increase pressure on the enemy king?"""
    enemy_king = board.king(board.turn)
    if enemy_king is None:
        return 0
    def pressure(b):
        # squares of the enemy king attacked by the side to move
        att = b.attackers(b.turn, enemy_king)
        return len(att)
    before = pressure(board)
    b2 = board.copy(stack=False)
    b2.push(move)
    after = pressure(b2)
    # also: does the piece land closer to the king?
    dist_before = chess.square_distance(move.from_square, enemy_king)
    dist_after = chess.square_distance(move.to_square, enemy_king)
    closer = 1 if dist_after < dist_before else 0
    return (after - before) + closer


def is_prophylactic(board, move):
    """Move that stops a concrete opponent plan (pawn advance to a key square,
    or exchanges off a piece that supports an attack)."""
    b2 = board.copy(stack=False)
    b2.push(move)
    score = 0
    # did we stop the opponent's pawn from advancing to a strong square?
    for pawn_sq in board.piece_map():
        p = board.piece_at(pawn_sq)
        if p is None or p.color != board.turn:
            continue
        # where could it go next
        for target in chess.SQUARES:
            d = chess.square_distance(pawn_sq, target)
            if d != 1:
                continue
            if not board.piece_at(target):
                continue
        # simpler proxy: our move captured or attacked a piece that was
        # defending a forward square
        if b2.is_capture(move):
            captured = board.piece_at(move.to_square)
            if captured and captured.piece_type in (chess.KNIGHT, chess.BISHOP,
                                                    chess.ROOK, chess.QUEEN):
                score += 1
    # did we move a piece to a square that controls the center / a key square?
    ctrl = b2.attacks(move.to_square)
    center = {chess.E4, chess.D4, chess.E5, chess.D5}
    if ctrl & center:
        score += 1
    return score


def analyse_game(moves_with_board, style):
    """moves_with_board: list of (board_before, move, mover_is_engine)"""
    stats = defaultdict(int)
    total = 0
    opening_developed = []
    pieces_at_20 = []

    for idx, (board, mv, is_engine) in enumerate(moves_with_board):
        if not is_engine:
            continue
        total += 1
        piece = board.piece_at(mv.from_square)
        if piece is None:
            continue

        see = static_exchange_loss(board, mv)
        if see < -50:
            stats["sacrifice"] += 1
        if board.is_capture(mv):
            stats["captures"] += 1

        if king_attack_delta(board, mv) > 0:
            stats["king_attack"] += 1

        if is_prophylactic(board, mv):
            stats["prophylaxis"] += 1

        # quiet trade: capture of a minor by a minor (simplification)
        if board.is_capture(mv):
            cap = board.piece_at(mv.to_square)
            if cap and cap.piece_type in (chess.KNIGHT, chess.BISHOP) \
               and piece.piece_type in (chess.KNIGHT, chess.BISHOP, chess.ROOK, chess.QUEEN):
                stats["quiet_trade"] += 1

        # castling
        if board.is_castling(mv):
            stats["castles"] += 1
            stats["castle_move_" + str(min(board.fullmove_number, 10))] += 1

        # early development in the first 10 moves
        if board.fullmove_number <= 12:
            if piece.piece_type in (chess.KNIGHT, chess.BISHOP):
                if chess.square_rank(mv.to_square) >= 2:
                    stats["develops_early"] += 1
            if piece.piece_type == chess.PAWN and board.fullmove_number <= 6:
                stats["early_pawn"] += 1

        # complexity: number of pieces still on the board
        stats["pieces_sum"] += len(board.piece_map())
        stats["plies"] += 1

        # material left on board
        mv_total = sum(PIECE_VALUE[board.piece_at(s).piece_type]
                       for s in board.piece_map()
                       if board.piece_at(s).piece_type != chess.KING)
        stats["material_sum"] += mv_total

    if total == 0:
        return None
    out = {k: v / total for k, v in stats.items() if k not in ("pieces_sum", "material_sum", "plies")}
    out["avg_pieces_on_board"] = stats["pieces_sum"] / max(1, stats["plies"])
    out["avg_material_on_board"] = stats["material_sum"] / max(1, stats["plies"])
    out["n_moves"] = total
    return out


def play_game(style, opponent_style, max_plies=160, movetime=90):
    """Play engine(style) vs engine(opponent_style), engine moves first."""
    eng = Engine(style)
    opp = Engine(opponent_style)
    board = chess.Board()
    history = []
    try:
        for ply in range(max_plies):
            if board.is_game_over():
                break
            engine_to_move = (ply % 2 == 0)
            e = eng if engine_to_move else opp
            mv = e.best_move(board, movetime)
            if mv is None or mv not in board.legal_moves:
                break
            history.append((board.copy(stack=False), mv, engine_to_move))
            board.push(mv)
    finally:
        eng.quit()
        opp.quit()
    return history


def main():
    games_per_style = int(sys.argv[1]) if len(sys.argv) > 1 else 2
    opponent = sys.argv[2] if len(sys.argv) > 2 else "tal"

    results = {}
    raw = {}
    for style in STYLES:
        agg = defaultdict(float)
        n = 0
        all_hist = []
        for g in range(games_per_style):
            # alternate colours so both sides get sampled
            hist = play_game(style, opponent)
            if not hist:
                continue
            all_hist.extend(hist)
            s = analyse_game(hist, style)
            if s:
                for k, v in s.items():
                    if k == "n_moves":
                        agg[k] += v
                    else:
                        agg[k] += v
                n += 1
        if n:
            results[style] = {k: v / n for k, v in agg.items()}
            raw[style] = len(all_hist)
    print(json.dumps({"results": results, "plies": raw}, indent=1))


if __name__ == "__main__":
    main()
