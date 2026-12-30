#!/bin/sh
# mydock Linux installer & repository configurator (POSIX sh)
# Usage: curl -fsSL https://singhcodes23.github.io/mydock/install.sh | sudo sh
#        curl -fsSL https://singhcodes23.github.io/mydock/install.sh | sudo sh -s -- [OPTIONS]

set -eu

REPO_OWNER="SinghCodes23"
REPO_NAME="mydock"
PAGES_BASE="https://singhcodes23.github.io/mydock"
RELEASES_BASE="https://github.com/SinghCodes23/mydock/releases"
APT_KEYRING="/usr/share/keyrings/mydock-archive-keyring.gpg"
APT_LIST="/etc/apt/sources.list.d/mydock.list"
RPM_REPO="/etc/yum.repos.d/mydock.repo"
ZYPPER_ALIAS="mydock"
LOCAL_PREFIX="/usr/local"
UPDATE_HELPER="/usr/local/bin/mydock-update"

DRY_RUN=0
REPO_ONLY=0
UNINSTALL=0
METHOD="auto"
VERSION=""

usage() {
    cat <<'EOF'
Usage: install.sh [OPTIONS]

Install mydock or configure its GPG-signed package repository on Linux.

Options:
  --method=<auto|apt|dnf|yum|zypper|pacman|tarball|appimage>
                        Select installation method (default: auto)
  --version=<ver>       Install a specific release version (e.g. 1.2.0)
  --repo-only           Configure the package repository without installing
  --uninstall           Remove mydock and/or its configured repository
  --dry-run             Print commands without executing them
  -h, --help            Show this help text and exit
EOF
}

log() {
    printf '[mydock] %s\n' "$*"
}

die() {
    printf '[mydock] error: %s\n' "$*" >&2
    exit 1
}

run_cmd() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run]'
        for arg in "$@"; do
            printf ' %s' "$arg"
        done
        printf '\n'
    else
        "$@"
    fi
}

write_file() {
    dest="$1"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] write %s:\n' "$dest"
        sed 's/^/  | /'
    else
        dir=$(dirname "$dest")
        mkdir -p "$dir"
        cat > "$dest"
    fi
}

need_cmd() {
    command -v "$1" >/dev/null 2>&1 || die "required command not found: $1"
}

check_root() {
    if [ "$DRY_RUN" -eq 1 ]; then
        return 0
    fi
    if [ "$(id -u)" -ne 0 ]; then
        die "this action requires root privileges; re-run with sudo"
    fi
}

detect_arch() {
    raw=$(uname -m)
    case "$raw" in
        x86_64|amd64)
            ARCH_DEB="amd64"
            ARCH_RPM="x86_64"
            ARCH_ARCH="x86_64"
            ARCH_UNAME="x86_64"
            ;;
        aarch64|arm64)
            ARCH_DEB="arm64"
            ARCH_RPM="aarch64"
            ARCH_ARCH="aarch64"
            ARCH_UNAME="aarch64"
            ;;
        *)
            ARCH_DEB="$raw"
            ARCH_RPM="$raw"
            ARCH_ARCH="$raw"
            ARCH_UNAME="$raw"
            ;;
    esac
}

detect_method() {
    if [ "$METHOD" != "auto" ]; then
        return 0
    fi
    if [ -r /etc/os-release ]; then
        # Read in a subshell so /etc/os-release fields like VERSION cannot clobber script variables.
        distro_id=$(
            # shellcheck disable=SC1091
            . /etc/os-release
            printf '%s' "${ID:-}"
        )
        distro_like=$(
            # shellcheck disable=SC1091
            . /etc/os-release
            printf '%s' "${ID_LIKE:-}"
        )
    else
        distro_id=""
        distro_like=""
    fi

    case " $distro_id $distro_like " in
        *" debian "*|*" ubuntu "*|*" linuxmint "*|*" zorin "*|*" pop "*)
            if command -v apt-get >/dev/null 2>&1; then
                METHOD="apt"
                return 0
            fi
            ;;
        *" fedora "*|*" rhel "*|*" centos "*|*" rocky "*|*" almalinux "*)
            if command -v dnf >/dev/null 2>&1; then
                METHOD="dnf"
                return 0
            fi
            if command -v yum >/dev/null 2>&1; then
                METHOD="yum"
                return 0
            fi
            ;;
        *" opensuse "*|*" opensuse-tumbleweed "*|*" opensuse-leap "*|*" suse "*|*" sles "*)
            if command -v zypper >/dev/null 2>&1; then
                METHOD="zypper"
                return 0
            fi
            ;;
        *" arch "*|*" manjaro "*|*" endeavouros "*)
            if command -v pacman >/dev/null 2>&1; then
                METHOD="pacman"
                return 0
            fi
            ;;
    esac

    if command -v apt-get >/dev/null 2>&1; then
        METHOD="apt"
    elif command -v dnf >/dev/null 2>&1; then
        METHOD="dnf"
    elif command -v yum >/dev/null 2>&1; then
        METHOD="yum"
    elif command -v zypper >/dev/null 2>&1; then
        METHOD="zypper"
    elif command -v pacman >/dev/null 2>&1; then
        METHOD="pacman"
    else
        METHOD="tarball"
    fi
}

resolve_version() {
    if [ -n "$VERSION" ]; then
        VERSION="${VERSION#v}"
        return 0
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        VERSION="1.2.0"
        return 0
    fi
    need_cmd curl
    api_url="https://api.github.com/repos/${REPO_OWNER}/${REPO_NAME}/releases/latest"
    tag=$(curl -fsSL "$api_url" | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)
    [ -n "$tag" ] || die "could not determine latest release version from GitHub API"
    VERSION="${tag#v}"
}

download_file() {
    url="$1"
    dest="$2"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] curl -fsSL %s -o %s\n' "$url" "$dest"
    else
        need_cmd curl
        curl -fsSL "$url" -o "$dest"
    fi
}

install_apt() {
    check_root
    log "Configuring GPG-signed APT repository (${PAGES_BASE}/apt)"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] mkdir -p /usr/share/keyrings\n'
        printf '[dry-run] curl -fsSL %s/gpg.key | gpg --dearmor --yes -o %s\n' "$PAGES_BASE" "$APT_KEYRING"
        printf '[dry-run] chmod 644 %s\n' "$APT_KEYRING"
    else
        need_cmd curl
        need_cmd gpg
        mkdir -p /usr/share/keyrings
        tmp_key=$(mktemp)
        trap 'rm -f "$tmp_key"' EXIT
        curl -fsSL "${PAGES_BASE}/gpg.key" -o "$tmp_key"
        gpg --dearmor --yes -o "$APT_KEYRING" "$tmp_key"
        chmod 644 "$APT_KEYRING"
        rm -f "$tmp_key"
        trap - EXIT
    fi

    write_file "$APT_LIST" <<EOF
deb [arch=${ARCH_DEB} signed-by=${APT_KEYRING}] ${PAGES_BASE}/apt stable main
EOF

    if [ "$REPO_ONLY" -eq 1 ]; then
        log "APT repository configured (skipping package install due to --repo-only)"
        return 0
    fi

    run_cmd apt-get update
    if [ -n "$VERSION" ]; then
        run_cmd apt-get install -y "mydock=${VERSION}"
    else
        run_cmd apt-get install -y mydock
    fi
    log "Installed mydock via apt. System updates (apt upgrade) will now keep it up to date."
}

install_rpm_repo() {
    mgr="$1"
    check_root
    log "Configuring GPG-signed RPM repository (${PAGES_BASE}/rpm)"
    write_file "$RPM_REPO" <<EOF
[mydock]
name=mydock
baseurl=${PAGES_BASE}/rpm
enabled=1
gpgcheck=1
repo_gpgcheck=1
gpgkey=${PAGES_BASE}/gpg.key
EOF

    if [ "$REPO_ONLY" -eq 1 ]; then
        log "RPM repository configured (skipping package install due to --repo-only)"
        return 0
    fi

    if [ -n "$VERSION" ]; then
        run_cmd "$mgr" install -y "mydock-${VERSION}"
    else
        run_cmd "$mgr" install -y mydock
    fi
    log "Installed mydock via ${mgr}. System updates (${mgr} upgrade) will now keep it up to date."
}

install_zypper() {
    check_root
    log "Configuring GPG-signed zypper repository (${PAGES_BASE}/rpm)"
    run_cmd rpm --import "${PAGES_BASE}/gpg.key"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] zypper --non-interactive removerepo %s || true\n' "$ZYPPER_ALIAS"
    else
        zypper --non-interactive removerepo "$ZYPPER_ALIAS" >/dev/null 2>&1 || true
    fi
    run_cmd zypper --non-interactive addrepo --refresh --gpgcheck "${PAGES_BASE}/rpm" "$ZYPPER_ALIAS"

    if [ "$REPO_ONLY" -eq 1 ]; then
        log "Zypper repository configured (skipping package install due to --repo-only)"
        return 0
    fi

    run_cmd zypper --non-interactive --gpg-auto-import-keys refresh "$ZYPPER_ALIAS"
    if [ -n "$VERSION" ]; then
        run_cmd zypper --non-interactive install "mydock=${VERSION}"
    else
        run_cmd zypper --non-interactive install mydock
    fi
    log "Installed mydock via zypper. System updates (zypper up) will now keep it up to date."
}

install_pacman() {
    if [ "$REPO_ONLY" -eq 1 ]; then
        die "--repo-only is not supported for pacman (installs release package directly)"
    fi
    check_root
    resolve_version
    pkg="mydock-${VERSION}-1-${ARCH_ARCH}.pkg.tar.zst"
    url="${RELEASES_BASE}/download/v${VERSION}/${pkg}"
    tmp_dir="/tmp/mydock-install.$$"
    log "Installing mydock v${VERSION} via pacman (${url})"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] curl -fsSL %s -o %s/%s\n' "$url" "$tmp_dir" "$pkg"
        printf '[dry-run] pacman -U --noconfirm %s/%s\n' "$tmp_dir" "$pkg"
        return 0
    fi
    mkdir -p "$tmp_dir"
    trap 'rm -rf "$tmp_dir"' EXIT
    download_file "$url" "${tmp_dir}/${pkg}"
    pacman -U --noconfirm "${tmp_dir}/${pkg}"
    rm -rf "$tmp_dir"
    trap - EXIT
    log "Installed mydock v${VERSION} via pacman."
}

install_update_helper() {
    mode="$1"
    write_file "$UPDATE_HELPER" <<EOF
#!/bin/sh
set -eu
exec sh -c 'curl -fsSL ${PAGES_BASE}/install.sh | sh -s -- --method=${mode} "\$@"' -- "\$@"
EOF
    run_cmd chmod 755 "$UPDATE_HELPER"
}

install_tarball() {
    if [ "$REPO_ONLY" -eq 1 ]; then
        die "--repo-only is not supported for tarball installation"
    fi
    check_root
    resolve_version
    asset="mydock-${VERSION}-linux-${ARCH_UNAME}.tar.gz"
    url="${RELEASES_BASE}/download/v${VERSION}/${asset}"
    tmp_dir="/tmp/mydock-install.$$"
    log "Installing mydock v${VERSION} tarball to ${LOCAL_PREFIX}"
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run] curl -fsSL %s -o %s/%s\n' "$url" "$tmp_dir" "$asset"
        printf '[dry-run] tar -xzf %s/%s -C %s\n' "$tmp_dir" "$asset" "$tmp_dir"
        printf '[dry-run] %s/mydock-%s-linux-%s/install-local.sh %s\n' "$tmp_dir" "$VERSION" "$ARCH_UNAME" "$LOCAL_PREFIX"
        install_update_helper "tarball"
        return 0
    fi
    mkdir -p "$tmp_dir"
    trap 'rm -rf "$tmp_dir"' EXIT
    download_file "$url" "${tmp_dir}/${asset}"
    tar -xzf "${tmp_dir}/${asset}" -C "$tmp_dir"
    sh "${tmp_dir}/mydock-${VERSION}-linux-${ARCH_UNAME}/install-local.sh" "$LOCAL_PREFIX"
    install_update_helper "tarball"
    rm -rf "$tmp_dir"
    trap - EXIT
    log "Installed mydock v${VERSION} to ${LOCAL_PREFIX}. Run 'sudo mydock-update' to update."
}

install_appimage() {
    if [ "$REPO_ONLY" -eq 1 ]; then
        die "--repo-only is not supported for appimage installation"
    fi
    check_root
    resolve_version
    asset="mydock-${VERSION}-${ARCH_UNAME}.AppImage"
    url="${RELEASES_BASE}/download/v${VERSION}/${asset}"
    appimage_dest="${LOCAL_PREFIX}/bin/mydock"
    log "Installing mydock v${VERSION} AppImage to ${appimage_dest}"
    run_cmd mkdir -p "${LOCAL_PREFIX}/bin"
    download_file "$url" "$appimage_dest"
    run_cmd chmod 755 "$appimage_dest"
    install_update_helper "appimage"
    log "Installed AppImage to ${appimage_dest}. Run 'sudo mydock-update' to update."
}

uninstall_mydock() {
    check_root
    case "$METHOD" in
        apt)
            log "Removing mydock package and APT repository configuration"
            if [ "$REPO_ONLY" -eq 0 ]; then
                run_cmd apt-get remove -y mydock
            fi
            run_cmd rm -f "$APT_LIST" "$APT_KEYRING"
            run_cmd apt-get update
            ;;
        dnf|yum)
            log "Removing mydock package and RPM repository configuration"
            if [ "$REPO_ONLY" -eq 0 ]; then
                run_cmd "$METHOD" remove -y mydock
            fi
            run_cmd rm -f "$RPM_REPO"
            ;;
        zypper)
            log "Removing mydock package and zypper repository configuration"
            if [ "$REPO_ONLY" -eq 0 ]; then
                run_cmd zypper --non-interactive remove mydock
            fi
            run_cmd zypper --non-interactive removerepo "$ZYPPER_ALIAS"
            ;;
        pacman)
            log "Removing mydock package via pacman"
            run_cmd pacman -Rns --noconfirm mydock
            ;;
        tarball)
            log "Removing tarball-installed mydock files from ${LOCAL_PREFIX}"
            run_cmd rm -f \
                "${LOCAL_PREFIX}/bin/mydock" \
                "${LOCAL_PREFIX}/bin/mydock-control" \
                "${LOCAL_PREFIX}/bin/mydock-update" \
                "${LOCAL_PREFIX}/share/applications/mydock.desktop" \
                "${LOCAL_PREFIX}/share/applications/mydock-control.desktop" \
                "${LOCAL_PREFIX}/share/metainfo/io.github.singhcodes23.mydock.metainfo.xml" \
                "${LOCAL_PREFIX}/share/icons/hicolor/512x512@2/apps/mydock.png" \
                "${LOCAL_PREFIX}/share/man/man1/mydock.1"
            run_cmd rm -rf "${LOCAL_PREFIX}/share/licenses/mydock"
            ;;
        appimage)
            log "Removing AppImage-installed mydock from ${LOCAL_PREFIX}"
            run_cmd rm -f "${LOCAL_PREFIX}/bin/mydock" "$UPDATE_HELPER"
            ;;
        *)
            die "unsupported uninstall method: ${METHOD}"
            ;;
    esac
    log "Uninstall complete."
}

parse_args() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --dry-run)
                DRY_RUN=1
                ;;
            --repo-only)
                REPO_ONLY=1
                ;;
            --uninstall)
                UNINSTALL=1
                ;;
            --method=*)
                METHOD="${1#--method=}"
                ;;
            --method)
                shift
                [ "$#" -gt 0 ] || die "--method requires an argument"
                METHOD="$1"
                ;;
            --version=*)
                VERSION="${1#--version=}"
                ;;
            --version)
                shift
                [ "$#" -gt 0 ] || die "--version requires an argument"
                VERSION="$1"
                ;;
            -h|--help)
                usage
                exit 0
                ;;
            *)
                die "unknown option: $1 (try --help)"
                ;;
        esac
        shift
    done

    case "$METHOD" in
        auto|apt|dnf|yum|zypper|pacman|tarball|appimage)
            ;;
        *)
            die "invalid --method value: ${METHOD}"
            ;;
    esac

    if [ -n "$VERSION" ]; then
        VERSION="${VERSION#v}"
    fi
}

main() {
    parse_args "$@"
    detect_arch
    detect_method

    if [ "$UNINSTALL" -eq 1 ]; then
        uninstall_mydock
        return 0
    fi

    case "$METHOD" in
        apt)
            install_apt
            ;;
        dnf|yum)
            install_rpm_repo "$METHOD"
            ;;
        zypper)
            install_zypper
            ;;
        pacman)
            install_pacman
            ;;
        tarball)
            install_tarball
            ;;
        appimage)
            install_appimage
            ;;
    esac
}

main "$@"
