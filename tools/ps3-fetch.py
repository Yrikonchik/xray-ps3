#!/usr/bin/env python3
"""Fetch PS3 logs and screenshots over FTP (host-side debug helper).

The PS3 port writes its logs under /dev_hdd0/tmp (with USB/current-directory
fallbacks) and optional debug screenshots beside the log.  webMAN's FTP server
(or any anonymous FTP server on the console) exposes those files, so this
script copies them to the PC without FileZilla.

Required host:
  set PS3_FTP_HOST or pass --host (port 21, anonymous login by default;
  override --port/--user/--password as needed).
Defaults:
  remote    /dev_hdd0/tmp/ps3_*.log, /dev_hdd0/tmp/ps3_demo_*.png,
            /dev_hdd0/tmp/xrtest/_appdata_/logs/*.log, and the USB log fallbacks
  local     <XDG download dir>/xray-ps3-logs (override --out / PS3_FETCH_OUT)

Every fetch creates out/history/<timestamp>/ (with manifest.json) and keeps the
newest --keep snapshots (default 3).  The newest logs are also copied to the
output root and PNGs to out/screenshots/ for the usual working paths; a small
state file makes sure only files this script placed there are replaced/removed.

This is an optional debug tool: it is not compiled into the game, is not needed
for a normal build, and never copies logs or screenshots into the repository.
"""

from __future__ import annotations

import argparse
import contextlib
import fnmatch
import ftplib
import hashlib
import io
import json
import os
import posixpath
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Optional, Sequence

DEFAULT_PORT = int(os.environ.get("PS3_FTP_PORT", "21"))
DEFAULT_USER = os.environ.get("PS3_FTP_USER", "anonymous")
DEFAULT_PASSWORD = os.environ.get("PS3_FTP_PASSWORD", "")
DEFAULT_TIMEOUT = 15.0
DEFAULT_KEEP = 3

# Per-directory glob rules used when --remote/--match are not given.
DEFAULT_RULES: tuple[tuple[str, tuple[str, ...]], ...] = (
    ("/dev_hdd0/tmp", ("ps3_*.log", "ps3_demo_*.png")),
    ("/dev_hdd0/tmp/xrtest/_appdata_/logs", ("*.log",)),
    ("/dev_usb000", ("ps3_*.log", "ps3_demo_*.png")),
    ("/dev_usb001", ("ps3_*.log", "ps3_demo_*.png")),
)
DEFAULT_REMOTE_DIRS = tuple(directory for directory, _ in DEFAULT_RULES)
DEFAULT_PATTERNS = ("ps3_*.log", "ps3_demo_*.png")

STATE_FILE = ".ps3-fetch-latest.json"
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg"}


@dataclass(frozen=True)
class RemoteFile:
    directory: str
    name: str
    path: str
    size: Optional[int]
    modify: Optional[str]


def xdg_download_dir() -> Path:
    """Return the user's XDG download directory without hardcoding a locale."""
    env = os.environ.get("XDG_DOWNLOAD_DIR")
    if env:
        return Path(os.path.expandvars(env)).expanduser()
    xdg_user_dir = shutil.which("xdg-user-dir")
    if xdg_user_dir:
        try:
            value = subprocess.check_output(
                [xdg_user_dir, "DOWNLOAD"], stderr=subprocess.DEVNULL, text=True, timeout=3
            ).strip()
            if value and Path(value) != Path.home():
                return Path(value)
        except (OSError, subprocess.SubprocessError):
            pass
    return Path.home() / "Downloads"


def default_out_dir() -> Path:
    env = os.environ.get("PS3_FETCH_OUT")
    if env:
        return Path(os.path.expandvars(env)).expanduser()
    return xdg_download_dir() / "xray-ps3-logs"


def fmt_size(value: Optional[int]) -> str:
    if value is None:
        return "? B"
    return f"{value:,} B"


def remote_dir_clean(directory: str) -> str:
    directory = posixpath.normpath(directory.replace("\\", "/"))
    if not directory.startswith("/"):
        directory = "/" + directory
    return directory


def list_remote_dir(ftp: ftplib.FTP, directory: str) -> Optional[list[RemoteFile]]:
    """List one remote directory; None means it does not exist / cannot be read."""
    directory = remote_dir_clean(directory)
    try:
        entries = list(ftp.mlsd(directory))
        files: list[RemoteFile] = []
        for name, facts in entries:
            if name in (".", "..") or facts.get("type") != "file":
                continue
            size_text = facts.get("size")
            try:
                size = int(size_text) if size_text is not None else None
            except ValueError:
                size = None
            files.append(
                RemoteFile(
                    directory=directory,
                    name=name,
                    path=posixpath.join(directory, name),
                    size=size,
                    modify=facts.get("modify"),
                )
            )
        return files
    except (ftplib.error_perm, ftplib.error_proto, ftplib.error_temp):
        pass

    # Fallback for servers without MLSD: NLST + SIZE/MDTM.
    try:
        names = ftp.nlst(directory)
    except (ftplib.error_perm, ftplib.error_proto, ftplib.error_temp):
        return None
    files = []
    for raw in names:
        name = posixpath.basename(raw.rstrip("/"))
        if name in ("", ".", ".."):
            continue
        path = posixpath.join(directory, name)
        try:
            size = ftp.size(path)
        except (ftplib.Error, OSError):
            # Directories (and anything that cannot be sized) are skipped.
            continue
        modify = None
        try:
            reply = ftp.sendcmd(f"MDTM {path}")
            if reply.startswith("213 "):
                modify = reply[4:].strip()
        except (ftplib.Error, OSError):
            pass
        files.append(RemoteFile(directory, name, path, size, modify))
    return files


def collect_remote(
    ftp: ftplib.FTP,
    rules: Sequence[tuple[str, Sequence[str]]],
    verbose: bool = False,
) -> list[RemoteFile]:
    seen: set[str] = set()
    matched: list[RemoteFile] = []
    for directory, patterns in rules:
        entries = list_remote_dir(ftp, directory)
        if entries is None:
            print(f"ps3-fetch: skipping missing/unreadable remote dir: {directory}")
            continue
        count_before = len(matched)
        for entry in entries:
            if not any(fnmatch.fnmatchcase(entry.name, pattern) for pattern in patterns):
                continue
            if entry.path in seen:
                continue
            seen.add(entry.path)
            matched.append(entry)
        if verbose:
            print(
                f"ps3-fetch: {directory}: {len(entries)} file(s), "
                f"{len(matched) - count_before} matched"
            )
    matched.sort(key=lambda entry: entry.path)
    return matched


def assign_snapshot_names(files: Sequence[RemoteFile]) -> dict[str, str]:
    """Map remote path -> snapshot-relative path.

    Names are flattened when unique (the common case); duplicate basenames keep
    their remote path directories so nothing is overwritten.
    """
    counts: dict[str, int] = {}
    for entry in files:
        counts[entry.name] = counts.get(entry.name, 0) + 1
    used: set[str] = set()
    mapping: dict[str, str] = {}
    for entry in files:
        if counts[entry.name] == 1 and entry.name not in used:
            rel = entry.name
        else:
            parts = [
                part
                for part in entry.path.lstrip("/").split("/")
                if part and part not in (".", "..")
            ]
            rel = "/".join(parts) or entry.name
            if rel in used:
                stem, suffix = posixpath.splitext(rel)
                index = 1
                while f"{stem}-{index}{suffix}" in used:
                    index += 1
                rel = f"{stem}-{index}{suffix}"
        mapping[entry.path] = rel
        used.add(rel)
    return mapping


def latest_relative_path(local_rel: str) -> str:
    """Working-copy path under the output root: logs flat, images in screenshots/."""
    if "/" in local_rel:
        return local_rel
    suffix = Path(local_rel).suffix.lower()
    if suffix in IMAGE_SUFFIXES:
        return posixpath.join("screenshots", local_rel)
    return local_rel


def load_managed_latest(out: Path) -> set[str]:
    state_path = out / STATE_FILE
    if not state_path.is_file():
        return set()
    data = json.loads(state_path.read_text(encoding="utf-8"))
    managed = data.get("managed", [])
    if not isinstance(managed, list) or not all(isinstance(item, str) for item in managed):
        raise ValueError(f"invalid state file: {state_path}")
    return set(managed)


def is_within(root: Path, candidate: Path) -> bool:
    try:
        candidate.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def publish_latest(out: Path, snapshot: Path, local_rels: Sequence[str]) -> set[str]:
    """Copy the newest snapshot to the stable working paths and prune stale
    files that this script previously placed (manual files are left alone)."""
    old_managed = load_managed_latest(out)
    new_managed = {latest_relative_path(rel) for rel in local_rels}
    out.mkdir(parents=True, exist_ok=True)

    for rel in sorted(new_managed):
        if rel.startswith("../") or rel.startswith("/"):
            raise ValueError(f"unsafe local path: {rel}")
        # Find the snapshot file that maps to this working path.
        sources = [
            item for item in local_rels
            if latest_relative_path(item) == rel
        ]
        if not sources:
            continue
        src = snapshot / sources[0]
        dst = out / rel
        if not is_within(out, dst):
            raise ValueError(f"unsafe local path: {rel}")
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp = dst.with_name(f".{dst.name}.tmp-{os.getpid()}")
        shutil.copy2(src, tmp)
        os.replace(tmp, dst)

    for rel in sorted(old_managed - new_managed):
        target = out / rel
        if not is_within(out, target):
            continue
        if target.is_file() or target.is_symlink():
            target.unlink()
            parent = target.parent
            if parent != out:
                try:
                    parent.rmdir()
                except OSError:
                    pass

    state_path = out / STATE_FILE
    tmp_state = state_path.with_name(f".{state_path.name}.tmp-{os.getpid()}")
    tmp_state.write_text(
        json.dumps(
            {
                "updated_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "managed": sorted(new_managed),
            },
            indent=2,
            ensure_ascii=False,
        )
        + "\n",
        encoding="utf-8",
    )
    os.replace(tmp_state, state_path)
    return new_managed


def prune_history(history: Path, keep: int) -> list[str]:
    """Keep the newest `keep` snapshot dirs; never touch unmarked directories."""
    if not history.is_dir():
        return []
    snapshots = [
        entry
        for entry in history.iterdir()
        if entry.is_dir() and (entry / "manifest.json").is_file()
    ]
    snapshots.sort(key=lambda entry: entry.name, reverse=True)
    removed: list[str] = []
    for old in snapshots[keep:]:
        shutil.rmtree(old)
        removed.append(old.name)
    return removed


def download_one(
    ftp: ftplib.FTP, remote: RemoteFile, destination: Path, local_rel: str
) -> dict:
    destination.parent.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256()
    size = 0

    with destination.open("wb") as output:
        def on_chunk(chunk: bytes) -> None:
            nonlocal size
            output.write(chunk)
            digest.update(chunk)
            size += len(chunk)

        ftp.retrbinary(f"RETR {remote.path}", on_chunk, blocksize=64 * 1024)

    if remote.size is not None and size != remote.size:
        raise RuntimeError(
            f"size mismatch for {remote.path}: expected {remote.size}, got {size}"
        )
    return {
        "remote": remote.path,
        "local": local_rel,
        "size": size,
        "sha256": digest.hexdigest(),
        "remote_mtime": remote.modify,
    }


def make_snapshot_name(history: Path, now: datetime) -> str:
    base = now.strftime("%Y%m%d-%H%M%S")
    name = base
    index = 1
    while (history / name).exists():
        name = f"{base}-{index}"
        index += 1
    return name


def connect_ftp(args: argparse.Namespace) -> tuple[ftplib.FTP, str]:
    ftp = ftplib.FTP(timeout=args.timeout)
    ftp.encoding = "utf-8"
    welcome = ftp.connect(args.host, args.port)
    ftp.login(args.user, args.password)
    ftp.set_pasv(not args.active)
    return ftp, welcome


def build_rules(args: argparse.Namespace) -> list[tuple[str, tuple[str, ...]]]:
    if args.remote:
        patterns = tuple(args.match) if args.match else DEFAULT_PATTERNS
        return [(remote_dir_clean(directory), patterns) for directory in args.remote]
    if args.match:
        return [(directory, tuple(args.match)) for directory in DEFAULT_REMOTE_DIRS]
    return list(DEFAULT_RULES)


def run_self_test() -> int:
    failures = 0

    def check(condition: bool, message: str) -> None:
        nonlocal failures
        if not condition:
            failures += 1
            print(f"FAIL: {message}")

    with tempfile.TemporaryDirectory(prefix="ps3-fetch-selftest-") as temp:
        root = Path(temp)
        # Unique names flatten; duplicate basenames keep their remote paths.
        unique = [RemoteFile("/a", "ps3_demo.log", "/a/ps3_demo.log", 10, None)]
        check(assign_snapshot_names(unique) == {"/a/ps3_demo.log": "ps3_demo.log"},
              "unique basename should flatten")
        dup = [
            RemoteFile("/a", "same.log", "/a/same.log", 1, None),
            RemoteFile("/b", "same.log", "/b/same.log", 1, None),
        ]
        names = assign_snapshot_names(dup)
        check(names["/a/same.log"] == "a/same.log" and names["/b/same.log"] == "b/same.log",
              "duplicate basenames should keep directories")

        # History rotation keeps the newest N marked snapshots only.
        out = root / "out"
        history = out / "history"
        for index in range(4):
            snap = history / f"20260101-00000{index}"
            snap.mkdir(parents=True)
            (snap / "manifest.json").write_text("{}\n", encoding="utf-8")
        foreign = history / "manual-folder"
        foreign.mkdir()
        (foreign / "keep.txt").write_text("x", encoding="utf-8")
        removed = prune_history(history, 3)
        check(removed == ["20260101-000000"], "oldest marked snapshot should be pruned")
        check((history / "20260101-000003").is_dir(), "newest snapshot should remain")
        check(foreign.is_dir() and (foreign / "keep.txt").is_file(),
              "unmarked directory must not be touched")

        # Latest working copies replace only previously managed files.
        out.mkdir(parents=True, exist_ok=True)
        (out / "ps3_demo.log").write_text("old", encoding="utf-8")
        (out / "ps3_old_test.log").write_text("old-test", encoding="utf-8")
        (out / "screenshots").mkdir()
        (out / "screenshots" / "ps3_demo_old.png").write_bytes(b"old-png")
        (out / "screenshots" / "obs64_manual.png").write_bytes(b"manual")
        (out / STATE_FILE).write_text(
            json.dumps(
                {
                    "managed": [
                        "ps3_demo.log",
                        "ps3_old_test.log",
                        "screenshots/ps3_demo_old.png",
                    ]
                }
            ),
            encoding="utf-8",
        )
        snap = root / "snapshot"
        snap.mkdir()
        (snap / "ps3_demo.log").write_text("new", encoding="utf-8")
        (snap / "ps3_demo_frame_30.png").write_bytes(b"new-png")
        managed = publish_latest(
            out, snap, ["ps3_demo.log", "ps3_demo_frame_30.png"]
        )
        check(managed == {"ps3_demo.log", "screenshots/ps3_demo_frame_30.png"},
              "latest managed set mismatch")
        check((out / "ps3_demo.log").read_text(encoding="utf-8") == "new",
              "latest log should be replaced")
        check((out / "screenshots" / "ps3_demo_frame_30.png").read_bytes() == b"new-png",
              "latest screenshot should be copied to screenshots/")
        check(not (out / "ps3_old_test.log").exists(),
              "stale managed log should be removed")
        check(not (out / "screenshots" / "ps3_demo_old.png").exists(),
              "stale managed screenshot should be removed")
        check((out / "screenshots" / "obs64_manual.png").read_bytes() == b"manual",
              "unmanaged screenshot must remain")

    # Host is required unless self-testing; explicit --host and env work.
    with contextlib.redirect_stderr(io.StringIO()):
        try:
            parse_args([])
            check(False, "missing FTP host should be rejected")
        except SystemExit as exc:
            check(exc.code == 2, "missing FTP host should be an argparse error")
    check(parse_args(["--host", "192.0.2.10", "--dry-run"]).host == "192.0.2.10",
          "--host should be accepted")
    previous_host = os.environ.get("PS3_FTP_HOST")
    os.environ["PS3_FTP_HOST"] = "192.0.2.20"
    try:
        check(parse_args(["--dry-run"]).host == "192.0.2.20",
              "PS3_FTP_HOST should provide the host")
    finally:
        if previous_host is None:
            os.environ.pop("PS3_FTP_HOST", None)
        else:
            os.environ["PS3_FTP_HOST"] = previous_host

    if failures:
        print(f"ps3-fetch self-test: {failures} failure(s)")
        return 1
    print("ps3-fetch self-test: all checks passed")
    return 0


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Fetch PS3 logs/screenshots over FTP and keep the last N snapshots.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  PS3_FTP_HOST=<ps3-ip> tools/ps3-fetch.py\n"
            "  tools/ps3-fetch.py --host <ps3-ip> --out /tmp/ps3-logs\n"
            "  tools/ps3-fetch.py --host <ps3-ip> --remote /dev_hdd0/tmp --match '*.log' --match '*.png'\n"
            "  tools/ps3-fetch.py --host <ps3-ip> --dry-run\n"
            "  tools/ps3-fetch.py --self-test\n"
        ),
    )
    parser.add_argument("--host", default=os.environ.get("PS3_FTP_HOST") or None,
        help="FTP host (required unless --self-test; env PS3_FTP_HOST)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="FTP port (env PS3_FTP_PORT)")
    parser.add_argument("--user", default=DEFAULT_USER, help="FTP user (env PS3_FTP_USER)")
    parser.add_argument("--password", default=DEFAULT_PASSWORD, help="FTP password (env PS3_FTP_PASSWORD)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT, help="socket timeout in seconds")
    parser.add_argument("--active", action="store_true", help="use active FTP (default is passive)")
    parser.add_argument(
        "--remote", action="append", default=[], metavar="DIR",
        help="remote directory to scan (repeatable; replaces the default dirs)",
    )
    parser.add_argument(
        "--match", action="append", default=[], metavar="GLOB",
        help="filename glob to fetch (repeatable; default ps3_*.log, ps3_demo_*.png)",
    )
    parser.add_argument(
        "--out", type=Path, default=None,
        help="output root (default <XDG download dir>/xray-ps3-logs; env PS3_FETCH_OUT)",
    )
    parser.add_argument(
        "--keep", type=int, default=DEFAULT_KEEP,
        help=f"number of history snapshots to keep (default {DEFAULT_KEEP})",
    )
    parser.add_argument("--dry-run", action="store_true", help="list matching files, write nothing")
    parser.add_argument("--verbose", action="store_true", help="print per-directory scan counts")
    parser.add_argument("--self-test", action="store_true", help="run host-only unit checks and exit")
    args = parser.parse_args(argv)
    if not args.self_test and not args.host:
        parser.error("FTP host is required; pass --host or set PS3_FTP_HOST")
    if args.keep < 1:
        parser.error("--keep must be at least 1")
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    return args


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    if args.self_test:
        return run_self_test()

    out = (args.out if args.out is not None else default_out_dir()).expanduser()
    rules = build_rules(args)

    try:
        ftp, welcome = connect_ftp(args)
    except (OSError, ftplib.Error) as exc:
        print(
            f"ps3-fetch: error: cannot connect to {args.host}:{args.port} ({exc})",
            file=sys.stderr,
        )
        return 2

    try:
        if welcome:
            print(f"ps3-fetch: {welcome.strip()}")
        print(f"ps3-fetch: connected to {args.host}:{args.port} as {args.user}")
        files = collect_remote(ftp, rules, verbose=args.verbose)
        if not files:
            print("ps3-fetch: no matching files found", file=sys.stderr)
            return 1

        total_bytes = sum(entry.size or 0 for entry in files)
        if args.dry_run:
            print(f"ps3-fetch: dry run, {len(files)} file(s), {fmt_size(total_bytes)}:")
            for entry in files:
                print(f"  {entry.path} ({fmt_size(entry.size)})")
            return 0

        history = out / "history"
        history.mkdir(parents=True, exist_ok=True)
        now = datetime.now()
        snapshot_name = make_snapshot_name(history, now)
        temp_snapshot = history / f".incoming-{os.getpid()}-{snapshot_name}"
        temp_snapshot.mkdir()
        try:
            mapping = assign_snapshot_names(files)
            manifest_files = []
            for entry in files:
                local_rel = mapping[entry.path]
                info = download_one(ftp, entry, temp_snapshot / local_rel, local_rel)
                manifest_files.append(info)
                print(f"  {entry.path} -> {local_rel} ({fmt_size(info['size'])})")
            manifest = {
                "fetched_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "host": args.host,
                "port": args.port,
                "rules": [{"directory": directory, "patterns": list(patterns)}
                          for directory, patterns in rules],
                "files": manifest_files,
                "pruned": [],
            }
            (temp_snapshot / "manifest.json").write_text(
                json.dumps(manifest, indent=2, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            snapshot = history / snapshot_name
            temp_snapshot.rename(snapshot)
            temp_snapshot = None
        finally:
            if temp_snapshot is not None and temp_snapshot.exists():
                shutil.rmtree(temp_snapshot, ignore_errors=True)

        pruned = prune_history(history, args.keep)
        if pruned:
            manifest["pruned"] = pruned
            (snapshot / "manifest.json").write_text(
                json.dumps(manifest, indent=2, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )

        managed = publish_latest(out, snapshot, [info["local"] for info in manifest_files])
        print(
            f"ps3-fetch: {len(files)} file(s), {fmt_size(total_bytes)} -> {snapshot}"
        )
        print(f"ps3-fetch: latest working copies updated ({len(managed)} file(s)) in {out}")
        if pruned:
            print(f"ps3-fetch: pruned old snapshot(s): {', '.join(pruned)}")
        return 0
    except (OSError, ftplib.Error, RuntimeError, ValueError) as exc:
        print(f"ps3-fetch: error: {exc}", file=sys.stderr)
        return 2
    finally:
        try:
            ftp.quit()
        except (OSError, ftplib.Error):
            try:
                ftp.close()
            except OSError:
                pass


if __name__ == "__main__":
    sys.exit(main())
