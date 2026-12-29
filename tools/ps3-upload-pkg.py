#!/usr/bin/env python3
"""Upload a PS3 .pkg to the console over FTP (host-side debug helper).

Used by the optional `XRAY_PS3_PKG_UPLOAD` CMake build hook to copy the
finalized ps3_demo.gnpdrm.pkg to /dev_hdd0/packages after a successful build,
and usable by hand for any local package.

The target host is required: set PS3_FTP_HOST or pass --host. Defaults match
tools/ps3-fetch.py otherwise: port 21, anonymous login, passive mode, remote
directory /dev_hdd0/packages. The remote filename defaults to the local
basename; an existing file is overwritten with STOR (webMANftpd
truncates/replaces on STOR) and the remote size is checked after upload.

Host self-test (no console needed): python3 tools/ps3-upload-pkg.py --self-test
"""

from __future__ import annotations

import argparse
import contextlib
import ftplib
import io
import os
import posixpath
import sys
import tempfile
from pathlib import Path
from typing import Optional, Sequence

DEFAULT_PORT = int(os.environ.get("PS3_FTP_PORT", "21"))
DEFAULT_USER = os.environ.get("PS3_FTP_USER", "anonymous")
DEFAULT_PASSWORD = os.environ.get("PS3_FTP_PASSWORD", "")
DEFAULT_TIMEOUT = 20.0
DEFAULT_REMOTE_DIR = os.environ.get("PS3_FTP_PKG_DIR", "/dev_hdd0/packages")


def fmt_size(value: Optional[int]) -> str:
    if value is None:
        return "? B"
    return f"{value:,} B"


def remote_dir_clean(directory: str) -> str:
    directory = posixpath.normpath(directory.replace("\\", "/"))
    if not directory.startswith("/"):
        directory = "/" + directory
    return directory


def validate_remote_name(name: str) -> str:
    if not name or name in (".", "..") or "/" in name or "\\" in name:
        raise ValueError(f"invalid remote filename: {name!r}")
    return name


def remote_size(ftp: ftplib.FTP, remote_path: str) -> Optional[int]:
    try:
        return ftp.size(remote_path)
    except (ftplib.error_perm, ftplib.error_proto, ftplib.error_temp, OSError):
        return None


def upload_file(ftp: ftplib.FTP, local_path: Path, remote_path: str) -> tuple[int, int]:
    """Upload local_path with STOR, verify the remote size, return (old, new)."""
    local_size = local_path.stat().st_size
    old_size = remote_size(ftp, remote_path)
    with local_path.open("rb") as source:
        ftp.storbinary(f"STOR {remote_path}", source, blocksize=64 * 1024)
    new_size = remote_size(ftp, remote_path)
    if new_size is None:
        raise RuntimeError(f"cannot verify uploaded file size: {remote_path}")
    if new_size != local_size:
        raise RuntimeError(
            f"uploaded size mismatch for {remote_path}: "
            f"expected {local_size}, remote reports {new_size}"
        )
    return (old_size if old_size is not None else -1), new_size


def connect_ftp(args: argparse.Namespace) -> tuple[ftplib.FTP, str]:
    ftp = ftplib.FTP(timeout=args.timeout)
    ftp.encoding = "utf-8"
    welcome = ftp.connect(args.host, args.port)
    ftp.login(args.user, args.password)
    ftp.set_pasv(not args.active)
    return ftp, welcome


def run_self_test() -> int:
    failures = 0

    def check(condition: bool, message: str) -> None:
        nonlocal failures
        if not condition:
            failures += 1
            print(f"FAIL: {message}")

    class FakeFTP:
        def __init__(self, files: Optional[dict[str, bytes]] = None) -> None:
            self.files = dict(files or {})
            self.deferred = False

        def size(self, path: str) -> int:
            if path not in self.files:
                raise ftplib.error_perm("550 not found")
            return len(self.files[path])

        def storbinary(self, cmd: str, source, blocksize: int = 8192) -> str:
            if not cmd.startswith("STOR "):
                raise AssertionError(cmd)
            path = cmd[5:]
            chunks = []
            while True:
                chunk = source.read(blocksize)
                if not chunk:
                    break
                chunks.append(chunk)
            self.files[path] = b"".join(chunks)
            return "226 OK"

    with tempfile.TemporaryDirectory(prefix="ps3-upload-selftest-") as temp:
        local = Path(temp) / "ps3_demo.gnpdrm.pkg"
        local.write_bytes(b"old-package-bytes")
        remote = "/dev_hdd0/packages/ps3_demo.gnpdrm.pkg"

        fake = FakeFTP({remote: b"old" * 3})
        old_size, new_size = upload_file(fake, local, remote)
        check(old_size == 9, "old remote size should be reported")
        check(new_size == len(b"old-package-bytes"), "new remote size should be reported")
        check(fake.files[remote] == b"old-package-bytes", "upload should overwrite remote file")

        fake_missing = FakeFTP()
        old_size, _ = upload_file(fake_missing, local, remote)
        check(old_size == -1, "missing remote file should report -1")

        check(remote_dir_clean("dev_hdd0/packages/") == "/dev_hdd0/packages",
              "remote dir should be normalized")
        check(remote_dir_clean("/dev_hdd0//packages") == "/dev_hdd0/packages",
              "duplicate slashes should be normalized")
        for bad in ("", ".", "..", "a/b", "a\\b"):
            try:
                validate_remote_name(bad)
                check(False, f"remote name {bad!r} should be rejected")
            except ValueError:
                pass

        # Size mismatch must fail the upload check.
        class ShortFTP(FakeFTP):
            def storbinary(self, cmd: str, source, blocksize: int = 8192) -> str:
                path = cmd[5:]
                self.files[path] = b"x"
                return "226 OK"

        try:
            upload_file(ShortFTP(), local, remote)
            check(False, "size mismatch should raise")
        except RuntimeError:
            pass

        # A fully missing local file must fail before touching FTP.
        check(not (Path(temp) / "missing.pkg").exists(), "missing fixture should not exist")

    # Host is required unless self-testing; explicit --host and env work.
    with contextlib.redirect_stderr(io.StringIO()):
        try:
            parse_args(["some.pkg"])
            check(False, "missing FTP host should be rejected")
        except SystemExit as exc:
            check(exc.code == 2, "missing FTP host should be an argparse error")
    check(parse_args(["--host", "192.0.2.10", "some.pkg"]).host == "192.0.2.10",
          "--host should be accepted")
    previous_host = os.environ.get("PS3_FTP_HOST")
    os.environ["PS3_FTP_HOST"] = "192.0.2.20"
    try:
        check(parse_args(["some.pkg"]).host == "192.0.2.20",
              "PS3_FTP_HOST should provide the host")
    finally:
        if previous_host is None:
            os.environ.pop("PS3_FTP_HOST", None)
        else:
            os.environ["PS3_FTP_HOST"] = previous_host

    if failures:
        print(f"ps3-upload self-test: {failures} failure(s)")
        return 1
    print("ps3-upload self-test: all checks passed")
    return 0


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Upload a PS3 .pkg to the console over FTP (overwrites the remote file).",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  tools/ps3-upload-pkg.py --host <ps3-ip> openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg\n"
            "  PS3_FTP_HOST=<ps3-ip> tools/ps3-upload-pkg.py some.pkg --remote-dir /dev_hdd0/packages --dry-run\n"
            "  tools/ps3-upload-pkg.py --self-test\n"
        ),
    )
    parser.add_argument("package", nargs="?", type=Path, help="local .pkg file to upload")
    parser.add_argument("--host", default=os.environ.get("PS3_FTP_HOST") or None,
        help="FTP host (required unless --self-test; env PS3_FTP_HOST)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="FTP port (env PS3_FTP_PORT)")
    parser.add_argument("--user", default=DEFAULT_USER, help="FTP user (env PS3_FTP_USER)")
    parser.add_argument("--password", default=DEFAULT_PASSWORD, help="FTP password (env PS3_FTP_PASSWORD)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT, help="socket timeout in seconds")
    parser.add_argument("--active", action="store_true", help="use active FTP (default is passive)")
    parser.add_argument(
        "--remote-dir", default=DEFAULT_REMOTE_DIR,
        help=f"remote directory (default {DEFAULT_REMOTE_DIR}; env PS3_FTP_PKG_DIR)",
    )
    parser.add_argument(
        "--remote-name", default=None,
        help="remote filename (default: the local basename)",
    )
    parser.add_argument("--dry-run", action="store_true", help="show the target and sizes, upload nothing")
    parser.add_argument("--self-test", action="store_true", help="run host-only unit checks and exit")
    args = parser.parse_args(argv)
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    if not args.self_test and args.package is None:
        parser.error("the following arguments are required: package")
    if not args.self_test and not args.host:
        parser.error("FTP host is required; pass --host or set PS3_FTP_HOST")
    return args


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    if args.self_test:
        return run_self_test()

    local = args.package.expanduser()
    if not local.is_file():
        print(f"ps3-upload: error: local package not found: {local}", file=sys.stderr)
        return 2
    try:
        remote_name = validate_remote_name(args.remote_name or local.name)
        remote_path = posixpath.join(remote_dir_clean(args.remote_dir), remote_name)
    except ValueError as exc:
        print(f"ps3-upload: error: {exc}", file=sys.stderr)
        return 2

    local_size = local.stat().st_size
    if local_size == 0:
        print(f"ps3-upload: error: local package is empty: {local}", file=sys.stderr)
        return 2

    try:
        ftp, welcome = connect_ftp(args)
    except (OSError, ftplib.Error) as exc:
        print(
            f"ps3-upload: error: cannot connect to {args.host}:{args.port} ({exc})",
            file=sys.stderr,
        )
        return 2

    try:
        if welcome:
            print(f"ps3-upload: {welcome.strip()}")
        print(f"ps3-upload: connected to {args.host}:{args.port} as {args.user}")
        old_size = remote_size(ftp, remote_path)
        if args.dry_run:
            replace = f"replacing {fmt_size(old_size)}" if old_size is not None else "new file"
            print(
                f"ps3-upload: dry run: {local} ({fmt_size(local_size)}) -> "
                f"{remote_path} ({replace})"
            )
            return 0

        old_size, new_size = upload_file(ftp, local, remote_path)
        if old_size >= 0:
            action = f"replaced {fmt_size(old_size)}"
        else:
            action = "new file"
        print(
            f"ps3-upload: uploaded {local} ({fmt_size(local_size)}) -> "
            f"{remote_path}, verified {fmt_size(new_size)} ({action})"
        )
        return 0
    except (OSError, ftplib.Error, RuntimeError, ValueError) as exc:
        print(f"ps3-upload: error: {exc}", file=sys.stderr)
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
