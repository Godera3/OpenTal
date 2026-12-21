#!/usr/bin/env python3
"""Native messaging bridge between the Firefox extension and OpenTal UCI."""

import json
import os
import queue
import re
import struct
import subprocess
import sys
import threading
import time
from collections import deque
from pathlib import Path

HOST_NAME = "com.opental.analysis"
_ROOT_OVERRIDE = os.environ.get("OPENTAL_ROOT")
ROOT = Path(_ROOT_OVERRIDE).expanduser() if _ROOT_OVERRIDE else Path(__file__).resolve().parents[2]
_ENGINE_OVERRIDE = os.environ.get("OPENTAL_ENGINE")
if _ENGINE_OVERRIDE:
    _ENGINE_PATH = Path(_ENGINE_OVERRIDE).expanduser()
    ENGINE = (_ENGINE_PATH if _ENGINE_PATH.is_absolute() else ROOT / _ENGINE_PATH).resolve()
else:
    ENGINE = ROOT / "opental"
MAX_MOVES = 500
MIN_MOVETIME = 50
MAX_MOVETIME = 10000
MIN_DEPTH = 1
MAX_DEPTH = 30

SCORE_RE = re.compile(r"\bscore\s+(cp|mate)\s+(-?\d+)")
PV_RE = re.compile(r"\bpv\s+(.*)$")
MULTIPV_RE = re.compile(r"\bmultipv\s+(\d+)")
MOVE_RE = re.compile(r"[a-h][1-8][a-h][1-8][qrbn]?")
CASTLING_RE = re.compile(r"[KQkq]+")
EP_RE = re.compile(r"[a-h][36]")

MAX_FEN_LENGTH = 128
MAX_STDERR_LINES = 20
DEFAULT_LOG = (
    Path.home() / "Library/Logs/opental_native_host.log"
    if sys.platform == "darwin"
    else Path.home() / ".cache/opental_native_host.log"
)
HOST_LOG = Path(os.environ.get("OPENTAL_HOST_LOG", str(DEFAULT_LOG))).expanduser()

out_lock = threading.Lock()
stderr_lock = threading.Lock()
stderr_tail = deque(maxlen=MAX_STDERR_LINES)


def send(msg):
    try:
        data = json.dumps(msg, separators=(",", ":")).encode("utf-8")
        with out_lock:
            sys.stdout.buffer.write(struct.pack("<I", len(data)) + data)
            sys.stdout.buffer.flush()
    except Exception:
        try:
            sys.stdout.buffer.close()
        except Exception:
            pass
        os._exit(0)


def log_stderr(line):
    with stderr_lock:
        stderr_tail.append(line)
    try:
        HOST_LOG.parent.mkdir(parents=True, exist_ok=True)
        with HOST_LOG.open("a", encoding="utf-8") as log:
            log.write(line + "\n")
    except Exception:
        pass


def with_stderr(message):
    with stderr_lock:
        lines = list(stderr_tail)
    if lines:
        return message + " | engine stderr: " + " | ".join(lines[-3:])
    return message


def log_event(message):
    try:
        HOST_LOG.parent.mkdir(parents=True, exist_ok=True)
        with HOST_LOG.open("a", encoding="utf-8") as log:
            log.write(time.strftime("%Y-%m-%d %H:%M:%S") + " " + message + "\n")
    except Exception:
        pass


# Distinct end-of-stream sentinel. JSON `null` also parses to None, so None
# can no longer double as the EOF signal (that made a `null` message quit the
# host). recv() returns _EOF only for a real closed/short stdin.
_EOF = object()


class MessageTooLarge(ValueError):
    """Raised when the length prefix is invalid. The payload was NOT consumed,
    so the byte stream can no longer be trusted; the host must exit rather than
    continue and desynchronise."""


def recv():
    header = sys.stdin.buffer.read(4)
    if not header:
        return _EOF
    (length,) = struct.unpack("<I", header)
    if length <= 0 or length > 1024 * 1024:
        raise MessageTooLarge("native message too large or invalid length")
    payload = sys.stdin.buffer.read(length)
    if len(payload) != length:
        return _EOF
    return json.loads(payload.decode("utf-8"))


def clean_token(value, label, max_length=256):
    if (not isinstance(value, str) or len(value) > max_length
            or any(ord(char) < 0x20 or ord(char) == 0x7f for char in value)):
        raise ValueError("invalid " + label)
    return value


def valid_placement(placement):
    rows = placement.split("/")
    if len(rows) != 8:
        return False
    for row in rows:
        if not row:
            return False
        squares = 0
        for char in row:
            if char.isdigit():
                squares += int(char)
            elif char in "pnbrqkPNBRQK":
                squares += 1
            else:
                return False
        if squares != 8:
            return False
    return True


def clean_fen(value):
    fen = clean_token(value, "fen", MAX_FEN_LENGTH)
    if fen == "startpos":
        return fen
    parts = fen.split(" ")
    if len(parts) < 4 or len(parts) > 6 or any(not part for part in parts):
        raise ValueError("invalid fen: expected 4 to 6 fields")
    while len(parts) < 6:
        parts.append("0" if len(parts) == 4 else "1")
    placement, turn, castling, ep, halfmove, fullmove = parts
    if not valid_placement(placement) or turn not in ("w", "b"):
        raise ValueError("invalid fen: placement or side to move")
    if castling != "-":
        if not CASTLING_RE.fullmatch(castling) or len(set(castling)) != len(castling):
            raise ValueError("invalid fen: castling rights")
        castling = "".join(char for char in "KQkq" if char in castling)
    if ep != "-" and not EP_RE.fullmatch(ep):
        raise ValueError("invalid fen: en passant square")
    if not halfmove.isdigit() or not fullmove.isdigit():
        raise ValueError("invalid fen: move counters")
    return " ".join([placement, turn, castling, ep, halfmove, fullmove])


BOOL_OPTIONS = {"UseBook", "VerboseBook", "Ponder", "TalMode", "TalRandom", "TrollTalk"}
SPIN_OPTIONS = {
    "Hash": (1, 4096),
    "Threads": (1, 8),
    "MultiPV": (1, 12),
    "HumanStrength": (0, 100),
}
COMBO_OPTIONS = {"Style"}
# One list for every style check below - two hardcoded copies is how "troll"
# ended up missing from one of them (2026-12-22).
VALID_STYLES = {"tal", "morphy", "capablanca", "fischer", "petrosian", "nimzowitsch", "human", "troll"}


def parse_option(name, value):
    if name in BOOL_OPTIONS:
        if isinstance(value, bool):
            return "true" if value else "false"
        if isinstance(value, str) and value.lower() in {"true", "false"}:
            return value.lower()
        raise ValueError("invalid bool for " + name)
    if name in SPIN_OPTIONS:
        low, high = SPIN_OPTIONS[name]
        number = int(value)
        if number < low or number > high:
            raise ValueError(name + " out of range")
        return str(number)
    if name in COMBO_OPTIONS:
        if isinstance(value, str) and value in VALID_STYLES:
            return value
        raise ValueError("invalid style for " + name)
    raise ValueError("unknown option: " + name)


class EngineBridge:
    def __init__(self):
        if not ENGINE.is_file():
            raise RuntimeError(
                "OpenTal binary not found: " + str(ENGINE) + ". Build it with make in " + str(ROOT)
            )
        if not os.access(ENGINE, os.X_OK):
            raise RuntimeError("OpenTal binary is not executable: " + str(ENGINE))
        self.proc = None
        self.stdout_queue = None
        self.reader_thread = None
        self.stdin_lock = threading.Lock()
        # Serializes every "write commands + read engine replies" sequence.
        # Without it, configure() (main thread) and _run_search() (worker
        # thread) steal each other's lines from stdout_queue, a _wait_ready
        # then times out, and the except path _kill()s a healthy engine
        # mid-search -> "OpenTal engine exited during search".
        # Lock order: io_lock -> stdin_lock. _handshake/_wait_ready/_collect/
        # _start/_ensure must only be called with io_lock held.
        self.io_lock = threading.Lock()
        self.generation = 0
        self.requests = queue.Queue()
        self.movetime = 250
        self.depth = 12
        self.search_mode = "time"
        self.configured = {}
        self.name = "unknown"
        self.searching = False
        self._start()
        threading.Thread(target=self._search_loop, daemon=True).start()

    def _alive(self):
        return self.proc is not None and self.proc.poll() is None

    def _kill(self):
        p = self.proc
        self.proc = None
        self.searching = False
        if not p:
            return
        # Ask the engine to quit before killing it. Its quit hook archives any
        # in-progress game, so a shutdown or restart no longer silently drops
        # the game being played. Only SIGKILL if it does not exit in the grace
        # window (a dead engine skips straight through).
        try:
            if p.stdin and p.poll() is None:
                p.stdin.write("quit\n")
                p.stdin.flush()
        except Exception:
            pass
        try:
            p.wait(timeout=0.8)
            return
        except Exception:
            pass
        try:
            if p.stdin:
                p.stdin.close()
        except Exception:
            pass
        try:
            p.kill()
        except Exception:
            pass
        try:
            p.wait(timeout=1)
        except Exception:
            pass

    def _reader(self, proc, outq):
        try:
            while True:
                line = proc.stdout.readline()
                if line == "":
                    outq.put(None)
                    return
                outq.put(line.rstrip("\r\n"))
        except Exception:
            try:
                outq.put(None)
            except Exception:
                pass

    def _stderr_reader(self, proc):
        try:
            for line in proc.stderr:
                log_stderr(line.rstrip("\r\n"))
        except Exception:
            pass

    def _start(self):
        self._kill()
        with stderr_lock:
            stderr_tail.clear()
        self.stdout_queue = queue.Queue()
        self.proc = subprocess.Popen(
            [str(ENGINE)],
            cwd=str(ROOT),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.reader_thread = threading.Thread(target=self._reader, args=(self.proc, self.stdout_queue), daemon=True)
        self.reader_thread.start()
        threading.Thread(target=self._stderr_reader, args=(self.proc,), daemon=True).start()
        self.name = self._handshake()
        if self.configured:
            self._apply_options(self.configured)
        self._wait_ready(15)

    def _ensure(self):
        if not self._alive():
            self._start()

    def _readline(self, timeout):
        try:
            line = self.stdout_queue.get(timeout=max(0.0, timeout))
        except queue.Empty:
            return ""
        return line  # str or None (EOF)

    def _wait_ready(self, timeout):
        self._uci("isready")
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            line = self._readline(min(0.5, max(0.05, end - time.monotonic())))
            if line is None:
                raise RuntimeError(with_stderr("OpenTal exited waiting for readyok"))
            if line == "":
                continue
            if line.strip() == "readyok":
                return
        raise RuntimeError(with_stderr("Timed out waiting for readyok"))

    def _uci(self, command):
        with self.stdin_lock:
            if not self._alive() or not self.proc or not self.proc.stdin:
                raise RuntimeError("OpenTal is not running")
            try:
                self.proc.stdin.write(command + "\n")
                self.proc.stdin.flush()
                # Set while stdin_lock is held so stop() cannot miss the tiny
                # window between starting a search and recording that fact.
                if command.startswith("go "):
                    self.searching = True
            except Exception as exc:
                raise RuntimeError(with_stderr("OpenTal write failed: " + str(exc)))

    def _handshake(self):
        self._uci("uci")
        name = None
        end = time.monotonic() + 20
        while time.monotonic() < end:
            line = self._readline(min(0.5, max(0.05, end - time.monotonic())))
            if line is None:
                raise RuntimeError(with_stderr("OpenTal exited during UCI handshake"))
            if line == "":
                continue
            s = line.strip()
            if s.startswith("id name "):
                name = s[8:]
            elif s == "uciok":
                return name or "unknown"
        raise RuntimeError("Timed out during UCI handshake")

    def _apply_options(self, options):
        for name, value in options.items():
            parsed = parse_option(name, value)
            self._uci("setoption name " + name + " value " + parsed)
            self.configured[name] = value

    def configure(self, msg):
        options = msg.get("options", {})
        if options is None:
            options = {}
        if not isinstance(options, dict):
            raise ValueError("invalid options")
        movetime = msg.get("movetime", self.movetime)
        movetime = max(MIN_MOVETIME, min(MAX_MOVETIME, int(movetime)))
        depth = msg.get("depth", self.depth)
        depth = max(MIN_DEPTH, min(MAX_DEPTH, int(depth)))
        search_mode = msg.get("searchMode", self.search_mode)
        if search_mode not in ("time", "depth"):
            search_mode = self.search_mode

        # Tal-only switches do not apply to the other personalities: Tal
        # randomness would make a positional style (Petrosian, Capablanca)
        # play random moves. Force them off.
        options = dict(options or {})
        if options.get("Style", "tal") != "tal":
            options["TalRandom"] = False

        self.generation += 1
        self.stop()  # aborts any in-flight search so we get the lock quickly
        with self.io_lock:
            self._ensure()
            try:
                self._apply_options(options)
                self.movetime = movetime
                self.depth = depth
                self.search_mode = search_mode
                self._wait_ready(15)
            except Exception:
                # Only restart if the engine is actually dead. Killing a
                # healthy engine here races with the worker's search and
                # produces "exited during search".
                if not self._alive():
                    self._start()
                if options:
                    self._apply_options(options)
                self.movetime = movetime
                self.depth = depth
                self.search_mode = search_mode
                self._wait_ready(15)
        return {
            "type": "configured",
            "options": self.configured,
            "movetime": self.movetime,
            "depth": self.depth,
            "searchMode": self.search_mode,
            "engine": self.name,
        }

    def troll_event(self, msg):
        """Forward a page/game-state event from the extension to the engine.

        The engine's custom 'troll' command channel: context (puzzle vs game),
        the human's colour, and the site's official game-over result. Sent
        under io_lock so it serialises with searches - the engine is idle
        between searches and reads it as a normal command, never mid-search.
        """
        event = msg.get("event")
        value = msg.get("value")
        if event == "context":
            if value not in ("puzzle", "game", "unknown"):
                raise ValueError("invalid context")
            cmd = "troll context " + value
        elif event == "player":
            if value not in ("w", "b", "none"):
                raise ValueError("invalid player colour")
            cmd = "troll player " + value
        elif event == "gameover":
            if value not in ("w", "b", "draw"):
                raise ValueError("invalid game-over result")
            cmd = "troll gameover " + value
        else:
            raise ValueError("unknown troll event: " + str(event))
        with self.io_lock:
            self._ensure()
            self._uci(cmd)
        log_event("troll event: " + cmd)
        return {"type": "eventOk", "event": event, "value": value}

    def stop(self):
        with self.stdin_lock:
            # Idle stops are a no-op. Active stops only WRITE: stdout belongs
            # to the search worker/io_lock owner. Draining here used to steal
            # readyok from the worker and block configure() for 15 seconds.
            if not self.searching:
                return
            if self._alive() and self.proc and self.proc.stdin:
                try:
                    self.proc.stdin.write("stop\n")
                    self.proc.stdin.flush()
                except Exception:
                    pass
            self.searching = False
            # The engine finishes the cancelled search before processing the
            # next isready. _wait_ready() ignores its stale bestmove and waits
            # for readyok, which is the clean boundary before the next go.

    def analyse(self, msg):
        fen = clean_fen(msg.get("fen", "startpos"))
        moves = msg.get("moves", [])
        if not isinstance(moves, list) or len(moves) > MAX_MOVES:
            raise ValueError("invalid move list")
        moves = [clean_token(m, "move", 8) for m in moves]
        if any(not MOVE_RE.fullmatch(m) for m in moves):
            raise ValueError("invalid move: expected UCI coordinates")
        movetime = int(msg.get("movetime", self.movetime))
        movetime = max(MIN_MOVETIME, min(MAX_MOVETIME, movetime))
        depth = int(msg.get("depth", self.depth))
        depth = max(MIN_DEPTH, min(MAX_DEPTH, depth))
        search_mode = msg.get("searchMode", self.search_mode)
        if search_mode not in ("time", "depth"):
            search_mode = self.search_mode
        style = msg.get("style", "tal")
        if style not in VALID_STYLES:
            style = "tal"

        if fen == "startpos":
            position = "position startpos"
            if moves:
                position += " moves " + " ".join(moves)
        else:
            position = "position fen " + fen

        if len(position) > 4000:
            raise ValueError("position exceeds engine command buffer")

        self.generation += 1
        self.stop()
        self.requests.put((self.generation, msg.get("id"), position, search_mode, movetime, depth, style))

    def _collect(self, gen, mode, value):
        found = {}
        best = None
        if mode == "depth":
            # Configurable timeout for depth searches (default 30s instead of 120s)
            deadline = time.monotonic() + 30
        else:
            deadline = time.monotonic() + value / 1000 + 8
        while time.monotonic() < deadline:
            line = self._readline(min(0.25, max(0.02, deadline - time.monotonic())))
            if line is None:
                return found, None
            if line == "":
                continue
            s = line.strip()
            # A superseded search must still be read through bestmove before
            # io_lock is released. OpenTal discards most commands sent while a
            # search is active, so sending the next position/isready earlier
            # can lose those commands and stall the bridge for 15 seconds.
            if gen == self.generation and s.startswith("info ") and " score " in s:
                multipv = MULTIPV_RE.search(s)
                score = SCORE_RE.search(s)
                pv = PV_RE.search(s)
                if score and pv:
                    index = int(multipv.group(1)) if multipv else 1
                    pv_moves = pv.group(1).split()
                    if pv_moves:
                        found[index] = {
                            "move": pv_moves[0],
                            "pv": pv_moves,
                            "score": int(score.group(2)) if score.group(1) == "cp" else None,
                            "mate": int(score.group(2)) if score.group(1) == "mate" else None,
                        }
            elif s.startswith("bestmove "):
                parts = s.split()
                best = parts[1] if len(parts) > 1 else "(none)"
                self.searching = False
                return found, best
        return found, best

    def _run_search(self, gen, position, search_mode, movetime, depth, style):
        with self.io_lock:
            self.stop()  # abort anything stale still running
            self._ensure()
            if gen != self.generation:
                return {}, None
            self._uci("ucinewgame")
            self._uci(position)
            self._wait_ready(15)
            if gen != self.generation:
                return {}, None
            self._uci("setoption name Style value " + style)
            self._wait_ready(15)
            if gen != self.generation:
                return {}, None
            if search_mode == "depth":
                self._uci("go depth " + str(depth))
            else:
                self._uci("go movetime " + str(movetime))
            # If cancellation landed between the last generation check and go,
            # stop this newly started search too, then drain it to bestmove.
            if gen != self.generation:
                self.stop()
            return self._collect(gen, search_mode, depth if search_mode == "depth" else movetime)

    def _send_superseded(self, msg_id):
        """Settle a cancelled request so the background never waits forever."""
        if msg_id is not None:
            log_event("superseded id=" + str(msg_id))
            send({"type": "error", "id": msg_id, "message": "superseded"})

    def _search_loop(self):
        while True:
            gen, msg_id, position, search_mode, movetime, depth, style = self.requests.get()
            if gen != self.generation:
                self._send_superseded(msg_id)
                continue
            try:
                found, best = self._run_search(gen, position, search_mode, movetime, depth, style)
                # A newer request arrived while this search was running: the
                # result belongs to the previous position and must NOT be
                # sent - it would draw the old arrow over the new board.
                if gen != self.generation:
                    self._send_superseded(msg_id)
                    continue
                if best is None and self._alive():
                    self.stop()
                    f2, b2 = self._collect(gen, search_mode, 2)
                    if b2:
                        found.update(f2)
                        best = b2
                if gen != self.generation:
                    self._send_superseded(msg_id)
                    continue
                if best is None and not self._alive():
                    raise RuntimeError(with_stderr("OpenTal engine exited during search"))
                if best is None:
                    raise RuntimeError("No bestmove received from engine")
                if gen == self.generation:
                    result = self._result(msg_id, (found, best))
                    log_event("analysis id=" + str(msg_id) + " bestmove=" + str(result.get("bestmove")))
                    send(result)
            except Exception as exc:
                if gen != self.generation:
                    self._send_superseded(msg_id)
                    continue
                try:
                    if not self._alive():
                        with self.io_lock:
                            self._start()
                    found, best = self._run_search(gen, position, search_mode, movetime, depth, style)
                    if gen != self.generation:
                        self._send_superseded(msg_id)
                        continue
                    if best is None:
                        raise RuntimeError(str(exc))
                    result = self._result(msg_id, (found, best))
                    log_event("analysis id=" + str(msg_id) + " bestmove=" + str(result.get("bestmove")))
                    send(result)
                except Exception as exc2:
                    if gen == self.generation:
                        send({"type": "error", "id": msg_id, "message": str(exc2)})
                    else:
                        self._send_superseded(msg_id)

    def _result(self, msg_id, collected):
        found, best = collected
        top = found.get(1, {})
        lines = [found[k] for k in sorted(found) if k <= 3]
        return {
            "type": "analysis",
            "id": msg_id,
            "bestmove": best,
            "score": top.get("score"),
            "mate": top.get("mate"),
            "lines": lines,
        }


def self_test():
    """Human-readable smoke test used by install-native-host.py --check."""
    bridge = EngineBridge()
    try:
        bridge.configure({
            "searchMode": "time",
            "movetime": 200,
            "depth": 12,
            "options": {
                "Hash": 128,
                "Threads": 1,
                "MultiPV": 1,
                "UseBook": True,
                "Ponder": True,
                "Style": "tal",
                "TalMode": True,
                "TalRandom": False,
            },
        })
        _, best = bridge._run_search(bridge.generation, "position startpos", "time", 200, 12, "tal")
        if not best:
            raise RuntimeError("engine did not return a bestmove")
        print("engine:", bridge.name)
        print("bestmove:", best)
    finally:
        bridge._kill()
    return 0


def main():
    if "--self-test" in sys.argv:
        return self_test()

    log_event(
        "host started pid={pid} python={python} root={root} engine={engine} argv={argv}".format(
            pid=os.getpid(),
            python=sys.executable,
            root=ROOT,
            engine=ENGINE,
            argv=" ".join(sys.argv),
        )
    )
    try:
        bridge = EngineBridge()
    except Exception as exc:
        message = with_stderr(str(exc))
        log_event("fatal: " + message)
        send({"type": "fatal", "message": message})
        return
    send({"type": "ready", "engine": bridge.name, "host": HOST_NAME})
    log_event("ready: " + bridge.name)
    while True:
        try:
            msg = recv()
        except MessageTooLarge as exc:
            # Invalid length prefix: the payload was not consumed, so the
            # stream is desynchronised. Exit cleanly (with a reason) instead of
            # continuing to return misaligned responses; Firefox restarts the
            # host and the extension reconnects.
            log_event("fatal: " + str(exc))
            send({"type": "fatal", "message": str(exc)})
            break
        except Exception as exc:
            log_event("bad native message: " + str(exc))
            send({"type": "error", "message": "bad native message: " + str(exc)})
            continue
        if msg is _EOF:
            log_event("stdin closed")
            break
        if not isinstance(msg, dict):
            # Valid JSON that is not an object (list/string/number/boolean/null)
            # is not a request we can answer. Ignore it instead of calling
            # msg.get() below, which would raise AttributeError and crash the
            # host (rc=1).
            log_event("ignoring non-object native message: " + repr(msg)[:80])
            continue
        kind = msg.get("type")
        if kind != "ping":
            log_event("received " + str(kind))
        try:
            if kind == "ping":
                send({"type": "pong", "engine": bridge.name})
            elif kind == "analyse":
                bridge.analyse(msg)
            elif kind == "configure":
                send(bridge.configure(msg))
            elif kind == "trollEvent":
                send(bridge.troll_event(msg))
            elif kind == "stop":
                bridge.stop()
            elif kind == "quit":
                break
            else:
                send({"type": "error", "id": msg.get("id"), "message": "unknown type"})
        except Exception as exc:
            log_event("request failed: " + str(exc))
            send({"type": "error", "id": msg.get("id"), "message": str(exc)})
    try:
        bridge.stop()
        bridge._kill()
    except Exception:
        pass


if __name__ == "__main__":
    main()
