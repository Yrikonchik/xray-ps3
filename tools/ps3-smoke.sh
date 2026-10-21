#!/usr/bin/env bash
#
# Run a PS3 test executable under RPCS3 (headless) and check what it printed.
#
# Usage: tools/ps3-smoke.sh [path-to-executable]
#
# Requirements:
#   - RPCS3, either native (`rpcs3` in PATH) or the Flatpak net.rpcs3.RPCS3
#   - the official PS3 firmware installed in RPCS3 once
#     (File -> Install Firmware, Sony's public PS3UPDAT.PUP; it is not part of
#     this repository and must not be added to it)
#
# This validates what an emulator can validate: the executable boots, static
# initialisers run, the platform stubs resolve and the program reaches its end.
# It says nothing about real PPU timing, RSX/GCM or the 256 MB memory budget.
set -uo pipefail

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DEFAULT_TARGET="$REPO_ROOT/openxray/bin/ppc64/Release/ps3_xrcore_link_test"
TARGET=${1:-$DEFAULT_TARGET}
MARKER="[ps3] link test finished"
TIMEOUT_SECONDS=${PS3_SMOKE_TIMEOUT:-90}

die() { echo "ps3-smoke: $*" >&2; exit 1; }

[ -f "$TARGET" ] || die "no such file: $TARGET
  build it first: cmake --build build/ps3-openxray5 --target ps3_xrcore_link_test"

# --- pick a runner ---------------------------------------------------------
if command -v rpcs3 >/dev/null 2>&1; then
    RUNNER=(rpcs3)
    CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/rpcs3"
elif flatpak info net.rpcs3.RPCS3 >/dev/null 2>&1; then
    RUNNER=(flatpak run net.rpcs3.RPCS3)
    CONFIG_DIR="$HOME/.var/app/net.rpcs3.RPCS3/config/rpcs3"
else
    die "RPCS3 not found. Install it with: flatpak install flathub net.rpcs3.RPCS3"
fi

[ -d "$CONFIG_DIR/dev_flash" ] || die "RPCS3 has no PS3 firmware installed (looked in $CONFIG_DIR/dev_flash).
  Install it once from RPCS3: File -> Install Firmware, using Sony's official
  PS3UPDAT.PUP. The Flatpak may also need file access:
  flatpak override --user --filesystem=home net.rpcs3.RPCS3"

LOG="$CONFIG_DIR/RPCS3.log"
# Start from a clean log so a marker can never come from an earlier run.
rm -f "$LOG"

echo "ps3-smoke: target $TARGET"
echo "ps3-smoke: runner ${RUNNER[*]}"

timeout "$TIMEOUT_SECONDS" "${RUNNER[@]}" --no-gui "$TARGET" >/dev/null 2>&1
# A timeout (124) is not a failure by itself: RPCS3 often keeps running after
# the emulated program has finished. The log decides.

[ -f "$LOG" ] || die "RPCS3 produced no log at $LOG"

if grep -qF "$MARKER" "$LOG"; then
    echo "ps3-smoke: PASS"
    grep -F "[ps3]" "$LOG" | sed 's/^/    /'
    exit 0
fi

echo "ps3-smoke: FAIL - marker not found: $MARKER" >&2
echo "--- last 40 lines of $LOG ---" >&2
tail -40 "$LOG" >&2
exit 1
