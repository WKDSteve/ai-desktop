#!/usr/bin/env bash
# Remove ai-desktop for the current user (Linux, macOS), without administrator rights.
#
#   scripts/uninstall.sh
#
# Takes away the copy of scripts/build-install.sh / setup.sh and its launcher (setup.sh --uninstall),
# at AI_DESKTOP_PREFIX and AI_DESKTOP_BIN_DIR when they are set, as for the installation. Your API
# keys and settings are not touched. A second run finds nothing to do and says so; it is not an
# error. A server of this installation that still runs is an error: stop it first.

set -euo pipefail

fail() {
    printf 'uninstall.sh: %s\n' "$*" >&2
    exit 1
}

usage() {
    sed -n '2,/^$/p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        *)         fail "unknown option: $1 (try --help)" ;;
    esac
done

if [ "$(id -u)" = "0" ]; then
    fail "do not run this as root: it removes the installation of one user"
fi

# The default prefix of setup.sh.
prefix="${AI_DESKTOP_PREFIX:-$HOME/.local/share/ai-desktop}"
if [ ! -e "$prefix/app" ]; then
    printf 'ai-desktop is not installed in %s, nothing to do\n' "$prefix"
    exit 0
fi
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec bash "$HERE/setup.sh" --uninstall
