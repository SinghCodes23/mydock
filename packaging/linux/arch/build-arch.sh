#!/usr/bin/env bash
set -euo pipefail

# Build an Arch Linux .pkg.tar.zst package using makepkg.
# Usage: build-arch.sh [output-dir] [version] [--local]
# Note: makepkg refuses to run as root; invoke as a non-root user.

OUT_DIR="${1:-dist}"
VERSION="${2:-${MYDOCK_VERSION:-1.2.0}}"
MODE="${3:-}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"

if ! command -v makepkg >/dev/null 2>&1; then
  echo "Error: makepkg not found. Run this on Arch Linux with base-devel installed." >&2
  exit 1
fi

if [[ "$(id -u)" -eq 0 ]]; then
  echo "Error: makepkg must not be run as root. Run as an unprivileged build user." >&2
  exit 1
fi

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT

sed "s/^pkgver=.*/pkgver=${VERSION}/" "${SCRIPT_DIR}/PKGBUILD" > "${WORK_DIR}/PKGBUILD"

if [[ "${MODE}" == "--local" ]]; then
  tar \
    --exclude='.git' \
    --exclude='build' \
    --exclude='dist' \
    --exclude='staging' \
    --transform "flags=r;s,^\.,mydock-${VERSION}," \
    -czf "${WORK_DIR}/mydock-${VERSION}.tar.gz" \
    -C "${REPO_ROOT}" .
  sed -i "s|^source=.*|source=(\"mydock-${VERSION}.tar.gz\")|" "${WORK_DIR}/PKGBUILD"
fi

(
  cd "${WORK_DIR}"
  PKGDEST="${OUT_DIR}" makepkg -f --noconfirm --skipchecksums
)
echo "Built Arch package(s) in ${OUT_DIR}"
