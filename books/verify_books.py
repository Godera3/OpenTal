#!/usr/bin/env python3
"""Verify per-personality books with the PH-TAL2 statistical method.

Replay each player's games and, for every position where that player is to
move, check the book: was the position found, was the actual move present,
and was the book's top-weighted move the player's actual choice. Each book
is also tested against the Tal book as a control.
"""
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "testing"))
import chess
import chess.pgn
import chess.polyglot

PLAYERS = {
    "fischer": "fischer",
    "morphy": "morphy, paul",
    "capablanca": "capablanca",
    "petrosian": "petrosian",
    "nimzowitsch": "nimzowitsch, aaron",
}
MAX_GAMES = 150
MAX_PLIES = 40


def measure(name, needle, book_path):
    found = actual = top = total = ply_sum = 0
    with chess.polyglot.MemoryMappedReader(str(book_path)) as reader, \
            open(REPO / "books" / "pgn" / (name.capitalize() + ".pgn"),
                 encoding="utf-8", errors="replace") as fh:
        games = 0
        while games < MAX_GAMES:
            game = chess.pgn.read_game(fh)
            if game is None:
                break
            white = game.headers.get("White", "").lower()
            black = game.headers.get("Black", "").lower()
            if needle in white:
                side = chess.WHITE
            elif needle in black:
                side = chess.BLACK
            else:
                continue
            games += 1
            board = game.board()
            for ply, move in enumerate(game.mainline_moves()):
                if ply >= MAX_PLIES:
                    break
                if board.turn == side:
                    entries = list(reader.find_all(board))
                    if entries:
                        found += 1
                        ply_sum += ply
                        moves = [e.move for e in entries]
                        if move in moves:
                            actual += 1
                        best = max(entries, key=lambda e: e.weight)
                        if best.move == move:
                            top += 1
                    total += 1
                board.push(move)
    return found, actual, top, total, ply_sum


print("%-11s %-14s %8s %8s %8s %8s" % ("player", "book", "found", "move-in", "top=move", "avg-ply"))
for name, needle in PLAYERS.items():
    for label, book in (("own", REPO / "books" / (name + ".bin")),
                        ("ph-tal2 (ctl)", REPO / "books" / "ph-tal2.bin")):
        found, actual, top, total, ply_sum = measure(name, needle, book)
        if not total:
            continue
        print("%-11s %-14s %7.1f%% %7.1f%% %7.1f%% %8.1f" % (
            name, label,
            100.0 * found / total,
            100.0 * actual / found if found else 0,
            100.0 * top / found if found else 0,
            ply_sum / found if found else 0))