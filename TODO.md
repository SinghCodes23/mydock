# TODO

Turn each line into a GitHub Issue when you are ready (Issues tab > New issue), then close it from a
PR by writing `Fixes #12` in the PR description.

## Phase 2 verification (tested by you)
- [x] Click area: only the pill is clickable
- [x] Drag a file in: tile appears
- [x] Drag a tile out
- [x] Zip works, zip tile appears next to the files
- [x] Idle memory: 3.4 MB
- [ ] Double-click a zip tile to rename
- [ ] Snip button stages the screenshot
- [ ] Clipboard tab keeps the last 5 snippets, click copies

## Phase 2.1 (milestone) - dock polish
- [x] #1 Select several files with click-and-hold (marquee), drag them out together
- [x] #2 Zip only the selected files, everything when nothing is selected
- [x] #3 Dock opens only when files are in it (not a slide any more)
- [ ] #4 Navigation dots become small icons (approved, built on `feature/nav-icons`, needs your test)
- [ ] Follow-up: Snip / Clipboard are unreachable while the dock is empty - give the clipboard its own slide?

## Next up
- [ ] #5 Multi-drop: a file leaves the dock after 3 successful drag-outs (branch `feature/multi-drop`)
- [ ] Phase 2.2a animation engine (+ motion lab preview)
- [ ] Phase 2.2 clipboard + shelf slide (see docs/FEATURES.md)

## Phase 3
- [ ] MediaLyrics: GSMTC session, metadata, play / pause / next / prev, seek
- [ ] Album art to 64x64 via WIC
- [ ] Equalizer bars from `IAudioMeterInformation`
- [ ] Click song title -> source app to foreground
- [ ] LRCLIB synced lyrics (WinHTTP), ticker on the minimized pill
- [ ] AudioControl: mic mute, live mic dot, output switcher, volume

## Phase 4
- [ ] QuickLauncher (`Alt+Space`)
- [ ] Timer, stopwatch, pomodoro (+ Focus Assist toggle)
- [ ] Windows / Phone Link notification banners

## Phase 5
- [ ] `mydock_control.exe`: slide manager with drag-to-reorder
- [ ] Behavior rules, browser and game lists
- [ ] Hotkey recorders
- [ ] Appearance and placement

## Ideas / later
- [ ] Tray icon or a "Quit" in the control app (right-click menu is the only exit today)
- [ ] Start with Windows option
- [ ] Installer / release zip built by GitHub Actions
