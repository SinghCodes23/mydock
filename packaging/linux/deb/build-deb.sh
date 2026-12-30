#!/usr/bin/env bash
set -euo pipefail
umask 022

# Build a Debian/Ubuntu .deb package from a CMake install staging directory.
# Usage: build-deb.sh <staging-root> [output-dir] [version] [arch]

if [[ $# -lt 1 || $# -gt 4 ]]; then
  echo "Usage: $0 <staging-root> [output-dir] [version] [arch]" >&2
  exit 1
fi

STAGE_DIR="$(cd "$1" && pwd)"
OUT_DIR="${2:-dist}"
VERSION="${3:-${MYDOCK_VERSION:-1.2.0}}"
if [[ -n "${4:-}" ]]; then
  ARCH="$4"
elif command -v dpkg >/dev/null 2>&1; then
  ARCH="$(dpkg --print-architecture)"
else
  case "$(uname -m)" in
    x86_64|amd64) ARCH="amd64" ;;
    aarch64|arm64) ARCH="arm64" ;;
    *) ARCH="$(uname -m)" ;;
  esac
fi

if ! command -v dpkg-deb >/dev/null 2>&1; then
  echo "Error: dpkg-deb not found. Install dpkg to build .deb packages." >&2
  exit 1
fi

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT

PKG_ROOT="${WORK_DIR}/mydock_${VERSION}_${ARCH}"
mkdir -p "${PKG_ROOT}/DEBIAN" "${PKG_ROOT}/usr"

if [[ -d "${STAGE_DIR}/usr/bin" || -d "${STAGE_DIR}/usr/share" ]]; then
  cp -a "${STAGE_DIR}/usr/." "${PKG_ROOT}/usr/"
elif [[ -d "${STAGE_DIR}/bin" || -d "${STAGE_DIR}/share" ]]; then
  [[ -d "${STAGE_DIR}/bin" ]] && cp -a "${STAGE_DIR}/bin" "${PKG_ROOT}/usr/"
  [[ -d "${STAGE_DIR}/share" ]] && cp -a "${STAGE_DIR}/share" "${PKG_ROOT}/usr/"
else
  echo "Error: staging directory '${STAGE_DIR}' does not contain bin/ or usr/bin/" >&2
  exit 1
fi

# Verify expected payload paths
EXPECTED_PATHS=(
  "usr/bin/mydock"
  "usr/bin/mydock-control"
  "usr/share/applications/mydock.desktop"
  "usr/share/applications/mydock-control.desktop"
  "usr/share/metainfo/io.github.singhcodes23.mydock.metainfo.xml"
  "usr/share/icons/hicolor/512x512@2/apps/mydock.png"
  "usr/share/man/man1/mydock.1"
  "usr/share/licenses/mydock/LICENSE"
)
for rel in "${EXPECTED_PATHS[@]}"; do
  if [[ ! -e "${PKG_ROOT}/${rel}" ]]; then
    echo "Warning: expected file missing from staging directory: ${rel}" >&2
  fi
done

find "${PKG_ROOT}/usr" -type d -exec chmod 755 {} +
if [[ -d "${PKG_ROOT}/usr/share" ]]; then
  find "${PKG_ROOT}/usr/share" -type f -exec chmod 644 {} +
fi
if [[ -f "${PKG_ROOT}/usr/bin/mydock" ]]; then
  chmod 755 "${PKG_ROOT}/usr/bin/mydock"
fi
if [[ -f "${PKG_ROOT}/usr/bin/mydock-control" ]]; then
  chmod 755 "${PKG_ROOT}/usr/bin/mydock-control"
fi

INSTALLED_SIZE="$(du -sk "${PKG_ROOT}/usr" | awk '{print $1}')"

cat > "${PKG_ROOT}/DEBIAN/control" <<EOF
Package: mydock
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Maintainer: Mancirat Singh <singhcodes23@users.noreply.github.com>
Homepage: https://github.com/SinghCodes23/mydock
Depends: libgtk-4-1, libcairo2, libglib2.0-0t64 | libglib2.0-0, libcurl4t64 | libcurl4, libstdc++6
Recommends: libgtk4-layer-shell0, wireplumber | pulseaudio-utils, network-manager, bluez
Description: Floating top-edge dynamic notch for Linux desktops
 Native C++20 and GTK4 dynamic notch providing MPRIS2 media playback with
 synced lyrics, file drop shelf with ZIP archiving, clipboard history,
 timer/stopwatch/focus suite, quick launcher, notifications, and system
 controls.
EOF

cat > "${PKG_ROOT}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF

cat > "${PKG_ROOT}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF

chmod 755 "${PKG_ROOT}" "${PKG_ROOT}/DEBIAN"
chmod 644 "${PKG_ROOT}/DEBIAN/control"
chmod 755 "${PKG_ROOT}/DEBIAN/postinst" "${PKG_ROOT}/DEBIAN/postrm"

OUT_DEB="${OUT_DIR}/mydock_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "${PKG_ROOT}" "${OUT_DEB}"
echo "Built ${OUT_DEB}"
