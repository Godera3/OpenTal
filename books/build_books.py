#!/usr/bin/env python3
"""Build per-personality Polyglot opening books from PGN collections.

For every position where the named player is to move (first MAX_PLIES plies),
record the move they actually played, weighted by how often they played it.
Output is a Polyglot .bin (16-byte big-endian entries sorted by key) that
OpenTal's MainBook can load. Run from anywhere; paths derive from the repo.
"""
import collections
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "testing"))
import chess
import chess.pgn
import chess.polyglot

PLAYERS = {
    # "morphy, paul" not "morphy": his uncle Alonzo appears as an opponent.
    "fischer": "fischer",
    "morphy": "morphy, paul",
    "capablanca": "capablanca",
    "petrosian": "petrosian",
    "nimzowitsch": "nimzowitsch, aaron",
}
MAX_PLIES = 40  # 20 moves per side - opening repertoire, not endgame tablebase
PROMO = {chess.KNIGHT: 1, chess.BISHOP: 2, chess.ROOK: 3, chess.QUEEN: 4}


def polyglot_move(board, move):
    frm, to = move.from_square, move.to_square
    if board.is_castling(move):
        # Polyglot encodes castling as the king capturing its own rook.
        to = {chess.G1: chess.H1, chess.C1: chess.A1,
              chess.G8: chess.H8, chess.C8: chess.A8}[to]
    promo = PROMO.get(move.promotion, 0) if move.promotion else 0
    return (promo << 12) | (frm << 6) | to


def build(name, needle):
    src = REPO / "books" / "pgn" / (name.capitalize() + ".pgn")
    counts = collections.defaultdict(int)
    games = used = 0
    with open(src, encoding="utf-8", errors="replace") as fh:
        while True:
            game = chess.pgn.read_game(fh)
            if game is None:
                break
            games += 1
            white = game.headers.get("White", "").lower()
            black = game.headers.get("Black", "").lower()
            if needle in white:
                side = chess.WHITE
            elif needle in black:
                side = chess.BLACK
            else:
                continue
            used += 1
            board = game.board()
            for ply, move in enumerate(game.mainline_moves()):
                if ply >= MAX_PLIES:
                    break
                if board.turn == side:
                    key = chess.polyglot.zobrist_hash(board)
                    counts[(key, polyglot_move(board, move))] += 1
                board.push(move)
    entries = sorted((k, m, min(w, 65535)) for (k, m), w in counts.items())
    out = REPO / "books" / (name + ".bin")
    with open(out, "wb") as fh:
        for key, move, weight in entries:
            fh.write(struct.pack(">QHHI", key, move, weight, 0))
    print("%s: %d/%d games used, %d entries -> %s" % (name, used, games, len(entries), out))


if __name__ == "__main__":
    for player, pattern in PLAYERS.items():
        build(player, pattern)