#!/usr/bin/env python3
"""Register, check, or remove the OpenTal native messaging host for Firefox."""

import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

HOST_NAME = "com.opental.analysis"
EXTENSION_ID = "opental@local"
REPO_ROOT = Path(__file__).resolve().parents[2]
HOST_SCRIPT = Path(__file__).resolve().parent / "opental_native_host.py"


def manifest_path():
    """Firefox reads native messaging manifests from OS-specific directories."""
    if sys.platform == "darwin":
        return (
            Path.home()
            / "Library"
            / "Application Support"
            / "Mozilla"
            / "NativeMessagingHosts"
            / (HOST_NAME + ".json")
        )
    return Path.home() / ".mozilla" / "native-messaging-hosts" / (HOST_NAME + ".json")


def legacy_manifest_paths():
    """Old/other-platform locations we should clean up when possible."""
    paths = []
    if sys.platform == "darwin":
        paths.append(Path.home() / ".mozilla" / "native-messaging-hosts" / (HOST_NAME + ".json"))
    return paths


def runtime_dir():
    """Location for files Firefox needs to read without Desktop/Files access."""
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "OpenTal"
    return Path.home() / ".local" / "share" / "opental"


def launcher_path(destination):
    return destination.parent / "opental_native_host.sh"


def python_executable():
    # macOS ships /usr/bin/python3 via the command line tools and it does not
    # move when CLT is updated. Avoid resolving Framework symlinks into a
    # versioned path that can disappear after an upgrade.
    system_python = Path("/usr/bin/python3")
    if sys.platform == "darwin" and system_python.is_file():
        return system_python
    return Path(shutil.which("python3") or sys.executable).resolve()


def engine_path():
    override = os.environ.get("OPENTAL_ENGINE")
    if override:
        path = Path(override).expanduser()
        return (path if path.is_absolute() else REPO_ROOT / path).resolve()
    return REPO_ROOT / "opental"


def plain_copy(source, target):
    """Byte copy that deliberately does not carry macOS xattrs from the repo."""
    with open(source, "rb") as src, open(target, "wb") as dst:
        shutil.copyfileobj(src, dst)


def copy_file(source, target, executable=False):
    """Atomically copy without xattrs, so a running host never sees a partial binary."""
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + ".install-tmp")
    if temporary.exists():
        temporary.unlink()
    plain_copy(source, temporary)
    mode = source.stat().st_mode & 0o777
    if executable:
        mode |= 0o111
    os.chmod(temporary, mode)
    os.replace(temporary, target)


def copy_tree(source, target):
    if not source.is_dir():
        return
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(source, target, copy_function=plain_copy)


def installed_paths():
    root = runtime_dir()
    return root, root / "opental_native_host.py", root / "opental"


def launcher_env(destination):
    """Read the exports written into the launcher by install()."""
    launcher = launcher_path(destination)
    values = {}
    for line in launcher.read_text(encoding="utf-8").splitlines():
        if not line.startswith("export "):
            continue
        statement = line[len("export "):]
        if "=" not in statement:
            continue
        key, raw_value = statement.split("=", 1)
        try:
            parts = shlex.split(raw_value, comments=True)
        except ValueError:
            continue
        if parts:
            values[key] = parts[0]
    return values


def install():
    destination = manifest_path()
    destination.parent.mkdir(parents=True, exist_ok=True)

    source_engine = engine_path()
    if not source_engine.is_file():
        raise RuntimeError("OpenTal binary not found: " + str(source_engine) + " (build it with make)")
    if not os.access(source_engine, os.X_OK):
        raise RuntimeError("OpenTal binary is not executable: " + str(source_engine))

    HOST_SCRIPT.chmod(HOST_SCRIPT.stat().st_mode | 0o111)

    # Firefox is usually not granted access to ~/Desktop on macOS. Copy the
    # host, engine and books into Application Support so the browser-launched
    # process never needs to read the repo's protected location.
    root, host_script, engine = installed_paths()
    root.mkdir(parents=True, exist_ok=True)
    copy_file(HOST_SCRIPT, host_script, executable=True)
    copy_file(source_engine, engine, executable=True)
    copy_tree(REPO_ROOT / "books", root / "books")
    copy_tree(REPO_ROOT / "personalities", root / "personalities")

    launcher = launcher_path(destination)
    interpreter = python_executable()
    launcher.write_text(
        "\n".join([
            "#!/bin/sh",
            "export OPENTAL_ROOT=" + shlex.quote(str(root)),
            "export OPENTAL_ENGINE=" + shlex.quote(str(engine)),
            "exec {python} {script} \"$@\"".format(
                python=shlex.quote(str(interpreter)),
                script=shlex.quote(str(host_script)),
            ),
        ]) + "\n",
        encoding="utf-8",
    )
    launcher.chmod(launcher.stat().st_mode | 0o111)

    manifest = {
        "name": HOST_NAME,
        "description": "OpenTal UCI bridge for the OpenTal Firefox extension",
        "path": str(launcher),
        "type": "stdio",
        "allowed_extensions": [EXTENSION_ID],
    }
    destination.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    for old in legacy_manifest_paths():
        if old.exists() and old != destination:
            old.unlink()
            print("removed stale manifest", old)

    print("installed", destination)
    print("host launcher", launcher)
    print("runtime files", root)
    print("engine", engine)
    print("check: python3", HOST_SCRIPT.parent / "install-native-host.py", "--check")
    print("revert: python3", HOST_SCRIPT.parent / "install-native-host.py", "--uninstall")


def uninstall():
    destination = manifest_path()
    removed = False
    for path in [destination, launcher_path(destination)] + legacy_manifest_paths():
        if path.exists():
            path.unlink()
            print("removed", path)
            removed = True
    runtime = runtime_dir()
    if runtime.is_dir():
        shutil.rmtree(runtime)
        print("removed", runtime)
        removed = True
    if not removed:
        print("nothing to remove at", destination)


def check():
    destination = manifest_path()
    if not destination.is_file():
        raise RuntimeError("manifest missing: " + str(destination) + " (run with --install first)")

    manifest = json.loads(destination.read_text(encoding="utf-8"))
    if manifest.get("name") != HOST_NAME:
        raise RuntimeError("unexpected manifest name: " + str(manifest.get("name")))
    if EXTENSION_ID not in manifest.get("allowed_extensions", []):
        raise RuntimeError("manifest does not allow extension " + EXTENSION_ID)

    host = Path(manifest.get("path", ""))
    expected_host = launcher_path(destination)
    if host != expected_host and host.resolve() != HOST_SCRIPT.resolve():
        raise RuntimeError("manifest host path is not the OpenTal launcher or host script: " + str(host))
    if not host.is_file():
        raise RuntimeError("native host executable missing: " + str(host))
    if not os.access(host, os.X_OK):
        raise RuntimeError("native host is not executable: " + str(host))

    values = launcher_env(destination)
    root_value = values.get("OPENTAL_ROOT")
    engine_value = values.get("OPENTAL_ENGINE")
    if not root_value or not engine_value:
        raise RuntimeError("launcher is missing OPENTAL_ROOT/OPENTAL_ENGINE exports; reinstall")
    root = Path(root_value)
    host_script = root / "opental_native_host.py"
    binary = Path(engine_value)

    exec_lines = [
        line for line in host.read_text(encoding="utf-8").splitlines()
        if line.startswith("exec ")
    ]
    if not exec_lines:
        raise RuntimeError("launcher has no exec line; reinstall")
    try:
        exec_parts = shlex.split(exec_lines[0])
    except ValueError:
        exec_parts = []
    if len(exec_parts) < 3 or Path(exec_parts[2]) != host_script:
        raise RuntimeError("launcher does not execute the installed host script; reinstall")

    for path, label in [
        (host_script, "installed native host script"),
        (binary, "OpenTal binary"),
        (root / "books", "book directory"),
    ]:
        if not path.exists():
            raise RuntimeError(label + " missing: " + str(path) + " (run --install again)")
    if not os.access(binary, os.X_OK):
        raise RuntimeError("OpenTal binary is not executable: " + str(binary))

    # Run through the registered executable, not just the Python source, so
    # the check also validates the launcher and its absolute interpreter path.
    # Remove ambient overrides so a stale shell variable cannot make the check
    # validate a binary Firefox would never use.
    env = os.environ.copy()
    env.pop("OPENTAL_ENGINE", None)
    env.pop("OPENTAL_ROOT", None)
    result = subprocess.run(
        [str(host), "--self-test"],
        cwd=str(REPO_ROOT),
        text=True,
        capture_output=True,
        timeout=30,
        env=env,
    )
    if result.stdout:
        print(result.stdout.rstrip())
    if result.returncode != 0:
        if result.stderr:
            print(result.stderr.rstrip(), file=sys.stderr)
        raise RuntimeError("native host self-test failed")

    print("OK: manifest, host launcher, runtime files, and UCI handshake are valid")
    print("manifest:", destination)
    print("host:", host)
    print("engine:", binary)


def main():
    args = sys.argv[1:]
    known = {"--install", "--check", "--uninstall"}
    try:
        if any(arg not in known for arg in args):
            raise RuntimeError("usage: install-native-host.py [--install|--check|--uninstall]")
        if "--uninstall" in args:
            uninstall()
        elif "--check" in args:
            check()
        elif not args or "--install" in args:
            install()
        else:
            raise RuntimeError("usage: install-native-host.py [--install|--check|--uninstall]")
    except Exception as exc:
        print("error:", exc, file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
