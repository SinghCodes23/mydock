#!/usr/bin/env bash
set -euo pipefail

# Build an .rpm package from the repository source tree using rpmbuild.
# Usage: build-rpm.sh [output-dir] [version]

OUT_DIR="${1:-dist}"
VERSION="${2:-${MYDOCK_VERSION:-1.2.0}}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
SPEC_FILE="${SCRIPT_DIR}/mydock.spec"

if ! command -v rpmbuild >/dev/null 2>&1; then
  echo "Error: rpmbuild not found. Install rpm-build to build .rpm packages." >&2
  exit 1
fi

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

TOPDIR="$(mktemp -d)"
trap 'rm -rf "${TOPDIR}"' EXIT
mkdir -p "${TOPDIR}"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}

SRC_TARBALL="${TOPDIR}/SOURCES/mydock-${VERSION}.tar.gz"
tar \
  --exclude='.git' \
  --exclude='build' \
  --exclude='dist' \
  --exclude='staging' \
  --transform "flags=r;s,^\.,mydock-${VERSION}," \
  -czf "${SRC_TARBALL}" \
  -C "${REPO_ROOT}" .

sed "s/^Version:.*/Version:        ${VERSION}/" "${SPEC_FILE}" > "${TOPDIR}/SPECS/mydock.spec"

rpmbuild \
  --define "_topdir ${TOPDIR}" \
  -ba "${TOPDIR}/SPECS/mydock.spec"

cp -v "${TOPDIR}"/RPMS/*/*.rpm "${OUT_DIR}/"
echo "Built RPM(s) in ${OUT_DIR}"
