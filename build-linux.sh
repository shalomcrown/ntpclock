#!/bin/bash
set -euo pipefail
# Build the Linux release and pack it as a DEB.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/prereqs.env
source "$ROOT/scripts/prereqs.env"
# shellcheck source=scripts/find-cmake.sh
source "$ROOT/scripts/find-cmake.sh"

BASE_VERSION="$(sed -n 's/^project(ntpclock VERSION \([0-9][0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
VERSION="${RELEASE_VERSION:-${BASE_VERSION}-$(date -u +%Y.%m%d.%H%M)}"

rm -f "$ROOT/build/linux-release"/*.deb
"$CMAKE" --preset linux-release "-DNTPCLOCK_RELEASE_VERSION=${VERSION}"
"$CMAKE" --build --preset linux-release
"$CTEST" --test-dir "$ROOT/build/linux-release" --output-on-failure
"$CMAKE" --build --preset linux-release --target package

mkdir -p "$ROOT/dist"
DEB_SRC="$ROOT/build/linux-release/ntpclock-${VERSION}-Linux.deb"
if [ ! -f "$DEB_SRC" ]; then
    echo "DEB build finished but ${DEB_SRC##*/} was not produced" >&2
    exit 1
fi
rm -f "$ROOT/dist"/ntpclock-*-Linux.deb
cp -f "$DEB_SRC" "$ROOT/dist/"
echo "DEB package:"
echo "  ${DEB_SRC##*/}"
