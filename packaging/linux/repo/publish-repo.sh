#!/usr/bin/env bash
set -euo pipefail
umask 022

# Build a static GitHub Pages site hosting GPG-signed APT and RPM repositories.
# Usage: publish-repo.sh <artifacts-dir> <output-site-dir> [gpg-key-id]

if [[ $# -lt 2 || $# -gt 3 ]]; then
  echo "Usage: $0 <artifacts-dir> <output-site-dir> [gpg-key-id]" >&2
  exit 1
fi

ARTIFACTS_DIR="$(cd "$1" && pwd)"
OUTPUT_DIR="$2"
GPG_KEY_ID="${3:-}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INSTALL_SH="${SCRIPT_DIR}/../install.sh"
PAGES_BASE="https://singhcodes23.github.io/mydock"
RELEASES_BASE="https://github.com/SinghCodes23/mydock/releases"

mkdir -p "${OUTPUT_DIR}"
OUTPUT_DIR="$(cd "${OUTPUT_DIR}" && pwd)"

# Copy installer script
if [[ -f "${INSTALL_SH}" ]]; then
  cp "${INSTALL_SH}" "${OUTPUT_DIR}/install.sh"
  chmod 755 "${OUTPUT_DIR}/install.sh"
fi

# Export public GPG key if requested
GPG_ARGS=(--batch --yes --pinentry-mode loopback)
if [[ -n "${GPG_PASSPHRASE:-}" ]]; then
  GPG_ARGS+=(--passphrase "${GPG_PASSPHRASE}")
fi

HAVE_GPG=0
if [[ -n "${GPG_KEY_ID}" ]]; then
  if command -v gpg >/dev/null 2>&1; then
    gpg --batch --yes --armor --export "${GPG_KEY_ID}" > "${OUTPUT_DIR}/gpg.key"
    HAVE_GPG=1
  else
    echo "Warning: gpg not found; skipping repository signing" >&2
  fi
fi

# Gather packages
mapfile -t DEB_FILES < <(find "${ARTIFACTS_DIR}" -type f -name '*.deb' | sort)
mapfile -t RPM_FILES < <(find "${ARTIFACTS_DIR}" -type f -name '*.rpm' | sort)

# ---------------------------------------------------------------------------
# APT repository
# ---------------------------------------------------------------------------
APT_DIR="${OUTPUT_DIR}/apt"
mkdir -p "${APT_DIR}/pool/main"

APT_ARCHES=()
if [[ ${#DEB_FILES[@]} -gt 0 ]]; then
  for deb in "${DEB_FILES[@]}"; do
    cp -f "${deb}" "${APT_DIR}/pool/main/"
  done

  declare -A ARCH_SEEN=()
  for deb in "${APT_DIR}/pool/main/"*.deb; do
    arch="$(dpkg-deb -f "${deb}" Architecture)"
    ARCH_SEEN["${arch}"]=1
  done

  for arch in $(printf '%s\n' "${!ARCH_SEEN[@]}" | sort); do
    APT_ARCHES+=("${arch}")
    bin_dir="${APT_DIR}/dists/stable/main/binary-${arch}"
    mkdir -p "${bin_dir}"
    (
      cd "${APT_DIR}"
      if command -v dpkg-scanpackages >/dev/null 2>&1; then
        dpkg-scanpackages --arch "${arch}" --multiversion pool/main /dev/null > "${bin_dir}/Packages"
      else
        python3 - "${arch}" "${bin_dir}/Packages" <<'PYEOF'
import hashlib, os, subprocess, sys
arch, out_path = sys.argv[1], sys.argv[2]
stanzas = []
for name in sorted(os.listdir("pool/main")):
    if not name.endswith(".deb"):
        continue
    path = os.path.join("pool/main", name)
    pkg_arch = subprocess.check_output(["dpkg-deb", "-f", path, "Architecture"], text=True).strip()
    if pkg_arch != arch:
        continue
    ctrl = subprocess.check_output(["dpkg-deb", "-f", path], text=True).rstrip()
    data = open(path, "rb").read()
    size = len(data)
    md5 = hashlib.md5(data).hexdigest()
    sha1 = hashlib.sha1(data).hexdigest()
    sha256 = hashlib.sha256(data).hexdigest()
    stanzas.append(
        f"{ctrl}\nFilename: {path}\nSize: {size}\nMD5sum: {md5}\nSHA1: {sha1}\nSHA256: {sha256}\n"
    )
with open(out_path, "w", encoding="utf-8") as fh:
    fh.write("\n".join(stanzas))
PYEOF
      fi
    )
    gzip -9nc "${bin_dir}/Packages" > "${bin_dir}/Packages.gz"
  done

  RELEASE_FILE="${APT_DIR}/dists/stable/Release"
  rm -f "${RELEASE_FILE}" "${APT_DIR}/dists/stable/InRelease" "${APT_DIR}/dists/stable/Release.gpg"
  TMP_RELEASE="$(mktemp)"
  if command -v apt-ftparchive >/dev/null 2>&1; then
    (
      cd "${APT_DIR}/dists/stable"
      apt-ftparchive \
        -o APT::FTPArchive::Release::Origin="mydock" \
        -o APT::FTPArchive::Release::Label="mydock" \
        -o APT::FTPArchive::Release::Suite="stable" \
        -o APT::FTPArchive::Release::Codename="stable" \
        -o APT::FTPArchive::Release::Architectures="${APT_ARCHES[*]}" \
        -o APT::FTPArchive::Release::Components="main" \
        -o APT::FTPArchive::Release::Description="Official APT repository for mydock" \
        release . > "${TMP_RELEASE}"
    )
  else
    {
      echo "Origin: mydock"
      echo "Label: mydock"
      echo "Suite: stable"
      echo "Codename: stable"
      echo "Date: $(LC_ALL=C date -Ru)"
      echo "Architectures: ${APT_ARCHES[*]}"
      echo "Components: main"
      echo "Description: Official APT repository for mydock"
      python3 - "${APT_DIR}/dists/stable" <<'PYEOF'
import hashlib, os, sys
base = sys.argv[1]
files = []
for root, _, names in os.walk(base):
    for n in sorted(names):
        if n in ("Release", "InRelease", "Release.gpg"):
            continue
        full = os.path.join(root, n)
        rel = os.path.relpath(full, base).replace(os.sep, "/")
        data = open(full, "rb").read()
        files.append((rel, len(data), data))
files.sort()
for label, algo in [("MD5Sum", hashlib.md5), ("SHA1", hashlib.sha1), ("SHA256", hashlib.sha256), ("SHA512", hashlib.sha512)]:
    print(f"{label}:")
    for rel, size, data in files:
        print(f" {algo(data).hexdigest()} {size:16d} {rel}")
PYEOF
    } > "${TMP_RELEASE}"
  fi
  mv "${TMP_RELEASE}" "${RELEASE_FILE}"
  chmod 644 "${RELEASE_FILE}"

  if [[ "${HAVE_GPG}" -eq 1 ]]; then
    gpg "${GPG_ARGS[@]}" -u "${GPG_KEY_ID}" --digest-algo SHA256 \
      --clearsign -o "${APT_DIR}/dists/stable/InRelease" "${RELEASE_FILE}"
    gpg "${GPG_ARGS[@]}" -u "${GPG_KEY_ID}" --digest-algo SHA256 \
      -abs -o "${APT_DIR}/dists/stable/Release.gpg" "${RELEASE_FILE}"
  fi
  echo "Published APT repository with ${#DEB_FILES[@]} .deb package(s) (${APT_ARCHES[*]})"
else
  echo "No .deb packages found in ${ARTIFACTS_DIR}; skipping APT index generation."
fi

# ---------------------------------------------------------------------------
# RPM repository
# ---------------------------------------------------------------------------
RPM_DIR="${OUTPUT_DIR}/rpm"
mkdir -p "${RPM_DIR}"

if [[ ${#RPM_FILES[@]} -gt 0 ]]; then
  for rpm_pkg in "${RPM_FILES[@]}"; do
    cp -f "${rpm_pkg}" "${RPM_DIR}/"
  done
  if command -v createrepo_c >/dev/null 2>&1; then
    createrepo_c --update "${RPM_DIR}"
    if [[ "${HAVE_GPG}" -eq 1 && -f "${RPM_DIR}/repodata/repomd.xml" ]]; then
      gpg "${GPG_ARGS[@]}" -u "${GPG_KEY_ID}" --detach-sign --armor \
        -o "${RPM_DIR}/repodata/repomd.xml.asc" "${RPM_DIR}/repodata/repomd.xml"
    fi
    echo "Published RPM repository with ${#RPM_FILES[@]} .rpm package(s)"
  else
    echo "Warning: createrepo_c not found; copied RPMs without generating repodata/" >&2
  fi
else
  echo "No .rpm packages found in ${ARTIFACTS_DIR}; skipping RPM index generation."
fi

# ---------------------------------------------------------------------------
# Landing page
# ---------------------------------------------------------------------------
cat > "${OUTPUT_DIR}/index.html" <<EOF
<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>mydock Linux Package Repository</title>
  <style>
    body { font-family: system-ui, -apple-system, sans-serif; max-width: 780px; margin: 2.5rem auto; padding: 0 1.25rem; line-height: 1.55; color: #1f2328; background: #fff; }
    pre { background: #0d1117; color: #e6edf3; padding: 0.9rem 1rem; border-radius: 8px; overflow-x: auto; }
    code { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; }
    h1, h2 { margin-top: 1.8rem; }
    a { color: #0969da; }
    .meta { color: #57606a; font-size: 0.95rem; }
  </style>
</head>
<body>
  <h1>mydock Linux Package Repository</h1>
  <p class="meta">Signed APT &amp; RPM repositories hosted on GitHub Pages. Updated automatically on every tagged release.</p>

  <h2>One-command install &amp; auto-update</h2>
  <pre><code>curl -fsSL ${PAGES_BASE}/install.sh | sudo sh</code></pre>
  <p>Supports Debian, Ubuntu, Zorin, Linux Mint, Pop!_OS (<code>apt</code>), Fedora, RHEL, Rocky, AlmaLinux (<code>dnf</code>/<code>yum</code>), openSUSE (<code>zypper</code>), Arch/Manjaro (<code>pacman</code>), plus tarball and AppImage fallbacks.</p>

  <h2>Repository endpoints</h2>
  <ul>
    <li>Installer script: <a href="${PAGES_BASE}/install.sh">${PAGES_BASE}/install.sh</a></li>
    <li>GPG public key: <a href="${PAGES_BASE}/gpg.key">${PAGES_BASE}/gpg.key</a></li>
    <li>APT repository: <code>deb [signed-by=/usr/share/keyrings/mydock-archive-keyring.gpg] ${PAGES_BASE}/apt stable main</code></li>
    <li>RPM repository: <code>${PAGES_BASE}/rpm</code></li>
    <li>GitHub Releases: <a href="${RELEASES_BASE}/latest">${RELEASES_BASE}/latest</a></li>
  </ul>

  <h2>Update commands</h2>
  <pre><code># Debian / Ubuntu / Zorin / Mint
sudo apt update &amp;&amp; sudo apt upgrade mydock

# Fedora / RHEL / Rocky / Alma
sudo dnf upgrade mydock

# openSUSE
sudo zypper up mydock</code></pre>

  <p class="meta">Generated on $(LC_ALL=C date -u '+%Y-%m-%d %H:%M UTC').</p>
</body>
</html>
EOF

echo "Site generated at ${OUTPUT_DIR}"
