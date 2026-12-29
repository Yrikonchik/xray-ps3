#!/bin/sh
# Report the PS3 toolchain identity and compare its PSL1GHT/ps3libraries commits
# with the tested pins in BUILDING.md.
#
# Usage: tools/ps3-toolchain-info.sh [PS3DEV] [PSL1GHT_PIN] [PS3LIBRARIES_PIN]
#
# Defaults: PS3DEV from $PS3DEV, pins f649a08 and b2efde5. Warnings are
# advisory: the script exits non-zero only when the PS3DEV directory is missing.
# In GitHub Actions the warnings are also emitted as ::warning:: annotations.

set -u

root=${1:-${PS3DEV:-}}
pin_psl1ght=${2:-f649a08}
pin_ps3libraries=${3:-b2efde5}

warn() {
    echo "ps3-toolchain: warning: $*" >&2
    if [ -n "${GITHUB_ACTIONS:-}" ]; then
        echo "::warning::$*"
    fi
}

check_pin() {
    name=$1
    actual=$2
    pin=$3
    if [ -z "$actual" ]; then
        warn "$name revision not found"
        return
    fi
    match=0
    case "$actual" in
        "$pin"*) match=1 ;;
        *)
            case "$pin" in
                "$actual"*) match=1 ;;
            esac
            ;;
    esac
    if [ "$match" -eq 1 ]; then
        echo "ps3-toolchain: $name $actual matches pin $pin"
    else
        warn "$name $actual differs from BUILDING.md pin $pin"
    fi
}

if [ -z "$root" ] || [ ! -d "$root" ]; then
    echo "ps3-toolchain: error: PS3DEV directory not found (${root:-unset})" >&2
    exit 2
fi

echo "ps3-toolchain: root $root"
if [ -x "$root/ppu/bin/ppu-g++" ]; then
    echo "ps3-toolchain: $("$root/ppu/bin/ppu-g++" --version 2>/dev/null | head -n 1)"
else
    warn "ppu-g++ not found under $root/ppu/bin"
fi

release_file="$root/build/ps3toolchain-release.txt"
if [ -f "$release_file" ]; then
    release=$(tr -d '\r\n' < "$release_file")
    echo "ps3-toolchain: release $release"
fi

build_txt="$root/build.txt"
if [ -f "$build_txt" ]; then
    echo "ps3-toolchain: $build_txt"
    sed 's/^/  /' "$build_txt"
    psl1ght=$(awk '$1 == "PSL1GHT" { print $2; exit }' "$build_txt")
    ps3libraries=$(awk '$1 == "ps3libraries" { print $2; exit }' "$build_txt")
    check_pin PSL1GHT "$psl1ght" "$pin_psl1ght"
    check_pin ps3libraries "$ps3libraries" "$pin_ps3libraries"
    exit 0
fi

warn "no $build_txt; cannot verify PSL1GHT/ps3libraries pins ($pin_psl1ght, $pin_ps3libraries)"

checked=0
for name in PSL1GHT ps3libraries; do
    checkout="$root/build/$name"
    if [ -e "$checkout/.git" ]; then
        actual=$(git -C "$checkout" rev-parse --short=7 HEAD 2>/dev/null || true)
        if [ -n "$actual" ]; then
            if [ "$name" = "PSL1GHT" ]; then
                check_pin "$name" "$actual" "$pin_psl1ght"
            else
                check_pin "$name" "$actual" "$pin_ps3libraries"
            fi
            checked=1
        fi
    fi
done
if [ "$checked" -eq 0 ]; then
    warn "no build/PSL1GHT or build/ps3libraries source checkout available either"
fi
exit 0
