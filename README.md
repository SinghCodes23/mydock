# mydock — Phase 1 + 2

Native Win32 / Direct2D / DirectComposition notch for Windows 10 2004+ / Windows 11. C++20, MSVC.

## Build (Visual Studio 2022)

Easiest: **File > Open > Folder...** and pick this folder (it contains `CMakeLists.txt`), choose
the `mydock.exe` startup item, **x64-Release**, press Ctrl+F5.

Command line (x64 Native Tools prompt):

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    build\mydock.exe

Quit: right-click the pill -> *Quit mydock*, or `taskkill /im mydock.exe`.

## Linux installation

### One-command install & automatic updates (`apt` / `dnf` / `yum` / `zypper`)

```sh
curl -fsSL https://singhcodes23.github.io/mydock/install.sh | sudo sh
```

This adds the GPG-signed repository for Debian/Ubuntu/Zorin/Mint/Pop!_OS (`apt`) or Fedora/RHEL/Rocky/Alma/openSUSE (`dnf`/`yum`/`zypper`) and installs `mydock`. After that, normal system updates automatically scan for and apply new releases:

- Debian / Ubuntu / Zorin / Mint / Pop!_OS: `sudo apt update && sudo apt upgrade`
- Fedora / RHEL / Rocky / Alma: `sudo dnf upgrade` (or `sudo yum upgrade`)
- openSUSE: `sudo zypper up`

Supported installer flags (pass via `sh -s -- <flags>`):

- `--repo-only` — configure the repository without installing `mydock`
- `--dry-run` — print the actions without modifying the system
- `--method=<auto|apt|dnf|yum|zypper|pacman|tarball|appimage>` — override auto-detection
- `--uninstall` — remove `mydock` and its configured repository / local install files

Example:

```sh
curl -fsSL https://singhcodes23.github.io/mydock/install.sh | sh -s -- --dry-run --method=apt
```

### Separate package downloads per provider

Download individual release packages from [GitHub Releases](https://github.com/SinghCodes23/mydock/releases/latest):

- **Debian / Ubuntu / Zorin / Mint**: `.deb` — `sudo apt install ./mydock_<version>_amd64.deb`
- **Fedora / RHEL / openSUSE**: `.rpm` — `sudo dnf install ./mydock-<version>-1.*.rpm` or `sudo zypper install ./mydock-<version>-1.*.rpm`
- **Arch Linux / Manjaro**: `.pkg.tar.zst` — `sudo pacman -U mydock-<version>-1-x86_64.pkg.tar.zst` (or build with the AUR-ready `packaging/linux/arch/PKGBUILD`)
- **Alpine Linux**: build with `packaging/linux/alpine/APKBUILD`
- **Universal Linux**: `.AppImage` (`chmod +x` and run directly) or `.tar.gz` (includes `install-local.sh` / `uninstall-local.sh`; the curl installer also provides `mydock-update` for tarball/AppImage installs)

### Build from source on Linux

Install build dependencies:

- **Debian / Ubuntu**: `cmake ninja-build pkg-config libgtk-4-dev libcurl4-openssl-dev` (optional: `libgtk4-layer-shell-dev`)
- **Fedora**: `cmake ninja-build pkgconf-pkg-config gtk4-devel libcurl-devel` (optional: `gtk4-layer-shell-devel`)
- **Arch Linux**: `cmake ninja pkgconf gtk4 curl` (optional: `gtk4-layer-shell`)

Then configure, build, and run tests:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

### Quick usage

- Start the notch: `mydock`
- Open settings: `mydock-control`
- CLI flags (forwarded to the running instance): `--toggle`, `--show`, `--hide`, `--launcher`, `--clipboard`, `--reload`, `--quit`, `--version`, `--check-update`
- **Wayland / GNOME note**: when built with `gtk4-layer-shell`, `mydock` anchors directly to the top edge on wlroots, KDE, Hyprland, and Sway. On GNOME Wayland, it falls back to a floating top-centered window.

## Phase 2 - File Dock

The dock is a **hard override**, not a slide: while 1+ files are staged or a file is being dragged
in, hover/click always opens the dock and the slide deck is locked until the dock is cleared. With an
empty dock you see your normal slides.

- **Select**: click and hold on empty space in the tile area and drag to draw a selection
  rectangle; click selects one tile, Ctrl+click toggles. Dragging a selected tile drags all selected.
- **Tiles**: icon, name, size. 5 visible, plain mouse wheel scrolls the row when there are more.
  Hover a tile for its x button.
- **Drag out**: press a tile and drag it into Explorer, WhatsApp, Discord, Gmail, a browser... Copy
  only, your originals are never moved. Each file stays for **3 successful drops** (`autoCleanAfterDrops`
  in `config.json`, `0` = never remove) so you can send it to a few places; small dots on the tile show
  how many are left. A cancelled drag counts nothing. A temp zip is deleted ~60 s after its tile is
  removed so the receiving app can finish reading it.
- **Zip**: with tiles selected the button reads *Zip 3* and packs only those; with nothing selected it
  packs everything. Click *Zip*, type a name (the box starts with `Archive_<YYYYMMDD_HHMMSS>` selected;
  Enter creates it, Esc cancels). The zip is written to `%TEMP%\mydock\` only - never next to your
  files - and appears as a new tile alongside the originals, ready to drag out. Double-click a zip
  tile to rename it later. Folders are zipped recursively; already-compressed formats are stored.
- **Snip**: launches Windows screen snip; the new screenshot is staged automatically (Screenshots
  folder watch, with a clipboard-image fallback when auto-save is off).
- **Clipboard** tab: last 5 copied text snippets (1 KB max each). Click one to copy it again.
  Items from password managers (clipboard-history opt-out formats) are never recorded.
- Temp zips / snips are removed when you remove the tile, press *Clear*, quit, or (stale ones)
  at the next start.

## Navigation icons

The dots under each slide are now small outline icons drawn as Direct2D paths (`src/Icons.cpp`, no image
files). Idle icons are dull grey; the active one is slightly larger and "lit": a soft halo, the line in its
slide's accent colour and a bright thin core, plus one small ripple that fades before it reaches the next icon. The full icon set (scissors, zip, clipboard, bell, copy, clear, tray, magnifier)
is already in the module for the next phases.

## Phase 1 test list

1. Hover expands (250 ms), leaving collapses after 300 ms. `"expandOnHover": false` = click.
2. Live reload: edit `config.json`, then in PowerShell
   `$e=[Threading.EventWaitHandle]::OpenExisting('Local\MyDockConfigChanged'); $e.Set()`
3. Press-and-pull the pill downward: past ~16 DIP it opens on release, otherwise springs back.
4. Browser focused: pill dims and clicks pass through; drag a file to the top edge -> dock opens.
5. Fullscreen video: pill fades out, top-edge hover peeks it.
6. Fullscreen game / `gameExes`: hidden, graphics released, working set trimmed.
7. **Click area**: only the pill itself is clickable now; everything left and right of it (browser
   tabs) is untouched.

## Notes

- Fullscreen / dormant detection treats any borderless fullscreen exe not in `browserExes` /
  `mediaExes` as a game. Add such apps to `mediaExes` to keep the pill.
- Measure memory as *Private Working Set* (Task Manager > Details). Driver DLLs inflate the number
  while the pill is visible; the dormant path releases the whole D3D/D2D/DComp stack.
- Third party: `src/third_party/miniz.*` (MIT, see `miniz.LICENSE`).
