#!/usr/bin/env python3
"""Test the native host's troll-event forwarding end to end.

Drives EngineBridge the way Firefox does: configure a Troll style, send
context/player/gameover events, run a search so the engine tracks a move,
then confirm the archived game carries the human's colour and the site's
result. Run from the repo root.
"""
import os
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "firefox-extension" / "native-host"))

tmp = tempfile.mkdtemp(prefix="host-event-")
os.environ["OPENTAL_TROLL_DIR"] = tmp

import opental_native_host as host  # noqa: E402

bridge = host.EngineBridge()
failures = []
try:
    bridge.configure({
        "searchMode": "time", "movetime": 200, "depth": 12,
        "options": {"Hash": 64, "Threads": 1, "MultiPV": 1, "UseBook": False,
                    "Ponder": False, "Style": "troll", "TrollTalk": True},
    })
    # human is Black; context is a live game
    bridge.troll_event({"event": "player", "value": "b"})
    bridge.troll_event({"event": "context", "value": "game"})
    # opponent (White) plays e4; engine tracks the position and its own reply
    _, best = bridge._run_search(bridge.generation, "position startpos moves e2e4",
                                 "time", 200, 12, "troll")
    print("engine reply:", best)
    # site says: Black (the human) won by resignation
    bridge.troll_event({"event": "gameover", "value": "b"})

    log = Path(tmp) / "games.log"
    lines = log.read_text().splitlines() if log.exists() else []
    print("archive:", lines)
    if not lines:
        failures.append("no game archived")
    else:
        parts = lines[-1].split("|")
        # G|epoch|side|result|plies|moves|startfen
        if len(parts) < 7:
            failures.append("archive line malformed: " + lines[-1])
        else:
            side, result = parts[2], parts[3]
            if side != "b":
                failures.append(f"side should be b (human), got {side}")
            if result != "W":
                failures.append(f"result should be W (black won), got {result}")
            if not parts[6].strip():
                failures.append("start FEN missing")

    # puzzle context must not archive
    bridge.troll_event({"event": "context", "value": "puzzle"})
    before = len(log.read_text().splitlines()) if log.exists() else 0
    bridge._run_search(bridge.generation, "position startpos", "time", 200, 12, "troll")
    after = len(log.read_text().splitlines()) if log.exists() else 0
    if after != before:
        failures.append("puzzle context archived a game")
finally:
    bridge._kill()

if failures:
    print("FAILURES:")
    for f in failures:
        print("  -", f)
    sys.exit(1)
print("HOST EVENT TEST PASSED")