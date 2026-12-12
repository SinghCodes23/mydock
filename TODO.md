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
- [x] #4 Navigation dots become small icons (white lit active icon, dull grey others)
- [ ] Follow-up: Snip / Clipboard are unreachable while the dock is empty - give the clipboard its own slide?

## Next up
- [x] #5 Multi-drop: a file leaves the dock after 3 successful drag-outs (branch `feature/multi-drop`)
- [ ] Phase 2.2a animation engine (+ motion lab preview)
- [x] Phase 2.2 clipboard + shelf slide: structure, split, select, clipboard rebuild + right-click menus (built)

## Deferred (from testing, do later)
- [ ] Hover-to-expand on the pill itself does not work (even with the desktop in front); revisit with the master Control Centre. Browser top strip works.
- [ ] Pill grows 4-5 px when the cursor approaches, so the user knows a click expands it
- [ ] Notification click-to-open-app feels annoying; rethink (maybe click opens the list, a second action opens the app)
- [ ] Test the notification chip in the open notch (needs hover/expand)
- [ ] Badge colour decision (plain white for now)
- [ ] LAST: the user's 2-3 notification improvements (not given yet) + the badge colour; ask for them when everything else is done
- [ ] Cleanup: remove the inert split-view plumbing (Deck regions, view_, sview_) now that the clipboard is a panel
- [ ] Optional: flared (concave) top corners on the pill so it melts into the screen edge, like a hardware notch
- [ ] Hinge motion on the touchpad (not reproduced by the user; left as is)
- [ ] Keyboard shortcuts to move through the deck (Ctrl+Alt+Left/Right)

## Phase 3
- [ ] MediaLyrics: GSMTC session, metadata, play / pause / next / prev, seek
- [ ] Album art to 64x64 via WIC
- [ ] Equalizer bars from `IAudioMeterInformation`
- [x] Click song title -> source app to foreground
- [ ] LRCLIB synced lyrics (WinHTTP), ticker on the minimized pill
- [ ] AudioControl: mic mute, live mic dot, output switcher, volume

## Phase 4
- [ ] QuickLauncher (`Alt+Space`)
- [x] Timer and stopwatch (Clock & Timer slide)
- [x] Pomodoro / Focus (built: Focus tab, silences banners while a block runs)
- [x] Timer mark on the music idle pill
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

## Idle pill: direct control (later)
- [ ] Middle-click on the idle music pill toggles play/pause
- [ ] Mouse wheel over the idle pill adjusts the playing app's volume; the level bars briefly show the volume
- [ ] Hover-to-expand on the desktop pill (works only on the browser strip today)
- [ ] "Next up" peek on the idle pill

## Priority rules for the idle pill (design agreed, not built)
One arbiter decides who owns the pill. Order, highest first:
1. Timer alert, alarms, critical battery
2. Notification banners (not in Do Not Disturb)
3. Toasts (Copied, battery info)
4. Song-change slide
5. Lyric line changes

- [ ] A higher item interrupts a lower one; the lower one jumps to its finished state (the new song just appears)
- [ ] Notifications that arrive during an alert wait their turn and stay in the bell list
- [ ] Trivial toasts ("Copied") are dropped under a banner; important ones (battery) queue and show afterwards; repeats refresh instead of stacking
- [ ] Nothing interrupts the user's own action (dragging a file, typing a time)
- [ ] A notification during a song change waits for the slide (under a second)
- [ ] Premium "Copied" toast (see discussion)

## Start with Windows / uninstall entry (to decide)
- [ ] Start-with-Windows option in settings (currently starts at logon)
- [ ] Listing in Settings > Apps (an installer or a registered uninstall entry)

- Notifications: in-notch menu to set Show/Bell/Mute per app (today: config.json only); optionally silence Windows' own banners (untested); prefer desktop app over Phone Link when deduping; notification badge colour; user's 2-3 improvements.

- Launcher v2: direct Windows Search results in the notch (today: recent files + a hand-off), pinned apps (right-click Pin), per-result quick actions, currency/time-zone answers, hover selection.
- Shelf slide layout pass (tiles vs. nav icons, scroll line) - waiting for details.

## Still queued
- Launcher: drag a result onto the shelf (needs the launcher to stay open while dragging).
- Notification grouping per app (one row with a count), per-app Show/Bell/Mute menu in the notch, per-app preview override, waiting notifications at start, click opens the right chat.
- Control app: slide manager, hotkeys, appearance (Phase 5 continues).
