#!/usr/bin/env bash
set -euo pipefail
umask 022

# Build a portable Linux tarball containing bin/, share/, install-local.sh, and uninstall-local.sh.
# Usage: build-tarball.sh <staging-root> [output-dir] [version] [arch]

if [[ $# -lt 1 || $# -gt 4 ]]; then
  echo "Usage: $0 <staging-root> [output-dir] [version] [arch]" >&2
  exit 1
fi

STAGE_DIR="$(cd "$1" && pwd)"
OUT_DIR="${2:-dist}"
VERSION="${3:-${MYDOCK_VERSION:-1.2.0}}"
ARCH="${4:-$(uname -m)}"

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT

PKG_NAME="mydock-${VERSION}-linux-${ARCH}"
PKG_ROOT="${WORK_DIR}/${PKG_NAME}"
mkdir -p "${PKG_ROOT}"

if [[ -d "${STAGE_DIR}/usr/bin" || -d "${STAGE_DIR}/usr/share" ]]; then
  [[ -d "${STAGE_DIR}/usr/bin" ]] && cp -a "${STAGE_DIR}/usr/bin" "${PKG_ROOT}/bin"
  [[ -d "${STAGE_DIR}/usr/share" ]] && cp -a "${STAGE_DIR}/usr/share" "${PKG_ROOT}/share"
elif [[ -d "${STAGE_DIR}/bin" || -d "${STAGE_DIR}/share" ]]; then
  [[ -d "${STAGE_DIR}/bin" ]] && cp -a "${STAGE_DIR}/bin" "${PKG_ROOT}/bin"
  [[ -d "${STAGE_DIR}/share" ]] && cp -a "${STAGE_DIR}/share" "${PKG_ROOT}/share"
else
  echo "Error: staging directory '${STAGE_DIR}' does not contain bin/ or usr/bin/" >&2
  exit 1
fi

find "${PKG_ROOT}" -type d -exec chmod 755 {} +
if [[ -d "${PKG_ROOT}/share" ]]; then
  find "${PKG_ROOT}/share" -type f -exec chmod 644 {} +
fi
if [[ -f "${PKG_ROOT}/bin/mydock" ]]; then
  chmod 755 "${PKG_ROOT}/bin/mydock"
fi
if [[ -f "${PKG_ROOT}/bin/mydock-control" ]]; then
  chmod 755 "${PKG_ROOT}/bin/mydock-control"
fi

cat > "${PKG_ROOT}/install-local.sh" <<'EOF'
#!/bin/sh
set -eu
PREFIX="${1:-/usr/local}"
SRC_DIR="$(cd "$(dirname "$0")" && pwd)"

mkdir -p "${PREFIX}/bin" "${PREFIX}/share"
cp -a "${SRC_DIR}/bin/." "${PREFIX}/bin/"
cp -a "${SRC_DIR}/share/." "${PREFIX}/share/"
chmod 755 "${PREFIX}/bin/mydock" "${PREFIX}/bin/mydock-control"

if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q "${PREFIX}/share/applications" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f "${PREFIX}/share/icons/hicolor" || true
fi

echo "Installed mydock to ${PREFIX}"
EOF

cat > "${PKG_ROOT}/uninstall-local.sh" <<'EOF'
#!/bin/sh
set -eu
PREFIX="${1:-/usr/local}"

rm -f \
  "${PREFIX}/bin/mydock" \
  "${PREFIX}/bin/mydock-control" \
  "${PREFIX}/share/applications/mydock.desktop" \
  "${PREFIX}/share/applications/mydock-control.desktop" \
  "${PREFIX}/share/metainfo/io.github.singhcodes23.mydock.metainfo.xml" \
  "${PREFIX}/share/icons/hicolor/512x512@2/apps/mydock.png" \
  "${PREFIX}/share/man/man1/mydock.1"
rm -rf "${PREFIX}/share/licenses/mydock"

if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q "${PREFIX}/share/applications" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f "${PREFIX}/share/icons/hicolor" || true
fi

echo "Removed mydock from ${PREFIX}"
EOF

chmod 755 "${PKG_ROOT}/install-local.sh" "${PKG_ROOT}/uninstall-local.sh"

OUT_TAR="${OUT_DIR}/${PKG_NAME}.tar.gz"
tar -czf "${OUT_TAR}" -C "${WORK_DIR}" "${PKG_NAME}"
echo "Built ${OUT_TAR}"
