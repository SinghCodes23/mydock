#!/usr/bin/env bash
set -euo pipefail
umask 022

# Build an AppImage package from a CMake install staging directory.
# Usage: build-appimage.sh <staging-root> [output-dir] [version] [arch]

if [[ $# -lt 1 || $# -gt 4 ]]; then
  echo "Usage: $0 <staging-root> [output-dir] [version] [arch]" >&2
  exit 1
fi

STAGE_DIR="$(cd "$1" && pwd)"
OUT_DIR="${2:-dist}"
VERSION="${3:-${MYDOCK_VERSION:-1.2.0}}"
ARCH="${4:-$(uname -m)}"

APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"
if ! command -v "${APPIMAGETOOL}" >/dev/null 2>&1; then
  echo "Error: '${APPIMAGETOOL}' not found." >&2
  echo "Download appimagetool from https://github.com/AppImage/appimagetool/releases" >&2
  echo "or set APPIMAGETOOL=/path/to/appimagetool and retry." >&2
  exit 1
fi

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT

APPDIR="${WORK_DIR}/mydock.AppDir"
mkdir -p "${APPDIR}/usr"

if [[ -d "${STAGE_DIR}/usr/bin" || -d "${STAGE_DIR}/usr/share" ]]; then
  cp -a "${STAGE_DIR}/usr/." "${APPDIR}/usr/"
elif [[ -d "${STAGE_DIR}/bin" || -d "${STAGE_DIR}/share" ]]; then
  [[ -d "${STAGE_DIR}/bin" ]] && cp -a "${STAGE_DIR}/bin" "${APPDIR}/usr/"
  [[ -d "${STAGE_DIR}/share" ]] && cp -a "${STAGE_DIR}/share" "${APPDIR}/usr/"
else
  echo "Error: staging directory '${STAGE_DIR}' does not contain bin/ or usr/bin/" >&2
  exit 1
fi

DESKTOP_SRC="${APPDIR}/usr/share/applications/mydock.desktop"
ICON_SRC="${APPDIR}/usr/share/icons/hicolor/512x512@2/apps/mydock.png"

if [[ ! -f "${DESKTOP_SRC}" ]]; then
  echo "Error: missing ${DESKTOP_SRC}" >&2
  exit 1
fi
if [[ ! -f "${ICON_SRC}" ]]; then
  echo "Error: missing ${ICON_SRC}" >&2
  exit 1
fi

cp "${DESKTOP_SRC}" "${APPDIR}/mydock.desktop"
cp "${ICON_SRC}" "${APPDIR}/mydock.png"
ln -sf mydock.png "${APPDIR}/.DirIcon"

cat > "${APPDIR}/AppRun" <<'EOF'
#!/bin/sh
set -eu
HERE="$(dirname "$(readlink -f "$0")")"
export PATH="${HERE}/usr/bin:${PATH}"
export XDG_DATA_DIRS="${HERE}/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
if [ -d "${HERE}/usr/lib" ]; then
  export LD_LIBRARY_PATH="${HERE}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi
exec "${HERE}/usr/bin/mydock" "$@"
EOF
chmod 755 "${APPDIR}/AppRun"

OUT_FILE="${OUT_DIR}/mydock-${VERSION}-${ARCH}.AppImage"
ARCH="${ARCH}" "${APPIMAGETOOL}" "${APPDIR}" "${OUT_FILE}"
echo "Built ${OUT_FILE}"
