# Linux Release Guide

Maintainer checklist for cutting Linux releases and hosting the auto-updating GPG-signed APT and RPM repositories on GitHub Pages (`https://singhcodes23.github.io/mydock/`).

## One-time setup

### 1. Generate a GPG signing key

```sh
gpg --full-generate-key
```

Choose RSA (4096-bit) or Ed25519 and note the resulting key ID (or email). Export the ASCII-armored private key:

```sh
gpg --armor --export-secret-keys <KEY_ID>
```

Keep the private key secret and rotate it before expiry.

### 2. Add GitHub Actions secrets

In the repository on GitHub, open **Settings → Secrets and variables → Actions** and add:

- `GPG_PRIVATE_KEY` — the full ASCII-armored output from `gpg --armor --export-secret-keys <KEY_ID>`
- `GPG_PASSPHRASE` *(optional)* — passphrase for the key, if one was set

### 3. Enable GitHub Pages

In **Settings → Pages**:

- Set **Source** to **Deploy from a branch**
- Select the `gh-pages` branch and folder **`/` (root)**
- Save (the workflow creates/updates `gh-pages` on the first release run)

## Cutting a release

1. Bump the version consistently in:
   - `src/linux/core/Version.hpp`
   - `CMakeLists.txt`
   - `packaging/linux/rpm/mydock.spec`
   - `packaging/linux/arch/PKGBUILD`
   - `packaging/linux/alpine/APKBUILD`
2. Commit the version bump, then tag and push:

   ```sh
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

3. `.github/workflows/linux-release.yml` automatically:
   - Builds `.deb`, `.rpm`, `.pkg.tar.zst`, `.AppImage`, and `.tar.gz` packages
   - Publishes the [GitHub Release](https://github.com/SinghCodes23/mydock/releases) with all package assets, `SHA256SUMS.txt`, and `install.sh`
   - Updates the `gh-pages` branch with signed APT (`apt/`) and RPM (`rpm/`) repository metadata, `gpg.key`, and `install.sh`

   You can also trigger the workflow manually via `workflow_dispatch` if needed.

## Verifying the live repository

After the workflow finishes and GitHub Pages deploys, verify the installer and repository URLs:

```sh
curl -fsSL https://singhcodes23.github.io/mydock/install.sh | sh -s -- --dry-run --method=apt
```

You can also smoke-test `--method=dnf` or `--method=zypper`, and confirm the exported public key is served at `https://singhcodes23.github.io/mydock/gpg.key`.
