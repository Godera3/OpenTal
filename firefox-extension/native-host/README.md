# OpenTal native messaging host

Supported on **Linux and macOS**. The same host and search lifecycle are used
on both platforms; only installation paths and launcher details differ.

Firefox cannot run the native `opental` executable directly from a WebExtension.
This host is a local Python process that Firefox starts through native messaging;
it wraps OpenTal's UCI interface over length-prefixed JSON on stdin/stdout.

## Install once

Build the engine first (`make clean && make` in the repo root), then run:

```bash
python3 native-host/install-native-host.py --install
python3 native-host/install-native-host.py --check
```

The installer writes the manifest to Firefox's platform-specific per-user
location:

- macOS: `~/Library/Application Support/Mozilla/NativeMessagingHosts/com.opental.analysis.json`
- Linux: `~/.mozilla/native-messaging-hosts/com.opental.analysis.json`

On macOS/Linux it also creates a small shell launcher with an absolute Python
path, so Firefox does not depend on the GUI environment's `PATH`. The allowed
extension ID is `opental@local`, matching the Firefox manifest. `--check`
verifies the manifest, launcher, installed runtime files, and UCI handshake.

The installer copies the host script, engine, and `books/` into
`~/Library/Application Support/OpenTal` on macOS (`~/.local/share/opental` on
Linux). Firefox launches those copies, so it does not need macOS Files &
Folders/Desktop permission to read the repository. Re-run `--install` after
rebuilding the engine to refresh the installed copy.

Revert:

```bash
python3 native-host/install-native-host.py --uninstall
```

No system packages are installed. Nothing is added to autostart; Firefox
launches the host only while the extension is active.

Host startup, request, and engine stderr events are written to
`~/Library/Logs/opental_native_host.log` on macOS
(`~/.cache/opental_native_host.log` elsewhere), and the last engine stderr
lines are included in error messages. Useful when diagnosing wrong-architecture
binaries, permission/TCC failures, or dyld errors. Set `OPENTAL_ENGINE` before
running `--install` to use a non-default engine; the installer copies it into
the runtime directory and writes that absolute path into the launcher.

## Behaviour

- Starts the installed `opental` copy with cwd set to its runtime directory so
  the `books/ph-tal2.bin` path resolves without touching the repository.
- Keeps one engine process alive, sending `ucinewgame` between positions.
- `MultiPV` is configurable from 1–3 (default 1). A new `analyse` or `configure`
  supersedes the search in flight and settles its request as `superseded`.
- Timed searches default to 250 ms (configurable from 50–10000 ms). Idle stop
  requests return immediately on Linux and macOS rather than adding a fixed
  delay; active searches can still be cancelled normally.

The protocol is documented in `../documentation/Native-Messaging-Protocol.md`.
