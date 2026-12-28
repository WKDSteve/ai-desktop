#!/usr/bin/env bash
# Build ai-desktop from this checkout and install it for the current user (Linux, macOS), without
# administrator rights.
#
#   scripts/build-install.sh [--build-only]
#
# The same entry point the other desktop apps have (scripts/build-install.sh, scripts/uninstall.sh).
# The work is scripts/setup.sh's: it checks the tools, vendors the two headers, builds with CMake,
# installs into ~/.local/share/ai-desktop with the launcher ~/.local/bin/ai-desktop and smoke-tests
# the copy. AI_DESKTOP_PREFIX and AI_DESKTOP_BIN_DIR name other places, as for setup.sh.
#
#   --build-only   build build/ai-desktop and stop (setup.sh --skip-install)

set -euo pipefail

fail() {
    printf 'build-install.sh: %s\n' "$*" >&2
    exit 1
}

usage() {
    sed -n '2,/^$/p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

BUILD_ONLY=0
while [ $# -gt 0 ]; do
    case "$1" in
        --build-only) BUILD_ONLY=1; shift ;;
        -h|--help)    usage; exit 0 ;;
        *)            fail "unknown option: $1 (try --help; scripts/setup.sh has more)" ;;
    esac
done

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ "$BUILD_ONLY" -eq 1 ]; then
    exec bash "$HERE/setup.sh" --skip-install
fi
if [ "$(id -u)" = "0" ]; then
    fail "do not run this as root: it installs for one user (--build-only builds)"
fi
exec bash "$HERE/setup.sh"
