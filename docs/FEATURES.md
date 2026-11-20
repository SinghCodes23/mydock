# mydock feature list (agreed so far)

Legend: [x] built, [ ] planned. Phase numbers match `docs/PHASES.md`.

## Done: Phases 1, 2, 2.1
- [x] Notch window, spring physics, hover / pull to open, live config reload
- [x] Click area limited to the pill; browser click-through; fullscreen video fade; game dormant; DND flag
- [x] Top-edge drop strip
- [x] File dock: drag in / out, zip with rename, marquee select, zip selected, dock only with files
- [x] Multi-drop: a file leaves the dock after 3 successful drag-outs, dots on the tile show drops left
- [x] Navigation icons (white lit active icon, dull grey others) replace the dots
- [x] Notification visuals (test via right-click): bell only when the list has items, soft orange corner glow while unread, Do Not Disturb = small swing + orange ball with glow, count when 2+ unread

## Phase 2.2 - Clipboard + Shelf slide
- [ ] Slides: Media, Control Centre, Clock, Clipboard (dock and launcher slides removed)
- [ ] Launcher = magnifier button top-left of Control Centre (Alt+Space still works)
- [ ] Clipboard slide splits in half when files are staged: clipboard left, shelf right, 2-3 horizontal cards each, last card fades at the divider / right edge
- [ ] Swipe (two-finger) or wheel moves clipboard-full <-> split <-> shelf-full, animated both ways; wheel scrolls content first, then changes view; no click-drag swipe
- [ ] Dragging a file in jumps to the shelf view
- [ ] Clipboard: 20 items, images at full pixel size (PNG on disk, thumbnails in RAM, ~100 MB cap), pinning, click = paste into the app you were using, Ctrl+Alt+V opens the slide, exclude-apps list, pause button, never records password-manager copies
- [ ] Snip in a shared header (scissors icon) + hotkey; Zip uses a zipper-file icon
- [ ] Right-click menus: shelf file (open, show in folder, copy path, remove, rename zip, zip selected), clipboard item (pin, paste plain text, delete, don't record this app)
- [ ] Bell top-right on every slide

## Phase 2.2a - Animation engine + look
- [ ] Display-synced frame clock (only while animating), smooth pill morph (width, height, corner radius), tuned springs (bouncy expand, quick collapse), reduce-motion support, speed slider (control app)
- [ ] Pure black pill, translucent glass panels, accent colour per slide
- [ ] Drop box: ripple on drop, tile landing bounce, empty-drag state (marching border, cursor glow, "Drop 3 files")
- [x] "Motion lab" HTML preview to tune the numbers before the C++ (published as an artifact)

## Phase 2.3 - Pill states + shared plumbing
- [ ] Idle pill shows HH:MM in the flush-top notch shape; digits roll each minute; hover shows large time + date
- [ ] Fullscreen mini pill (shows nothing; swinging bell when a notification arrives)
- [ ] PowerPoint slideshow hides everything; "hide for now" hotkey
- [ ] Hide for now (hotkey, timer, relaunch) and Do Not Disturb (30 min / 1 h / until tomorrow, moon icon)
- [ ] Pill right-click menu (DND, Hide for now, Quit); tray icon always present (same menu)
- [ ] One banner queue (priority + one DND rule); copy toast "Copied" with preview is its first user
- [ ] Battery banners

## Phase 3 - MediaLyrics + AudioControl
- [ ] Now Playing from Spotify / browsers, controls, 64x64 art, equalizer, click title -> source app (fixes "Spotify not detected")
- [ ] LRCLIB lyrics on the minimized pill
- [ ] Mic mute + hotkey, live mic dot, output switcher, volume

## Phase 4 - Launcher, Clock, Notifications
- [ ] Alt+Space launcher with real search
- [ ] Timer, stopwatch, pomodoro (+ DND)
- [ ] Notifications: permission test first, bell, banner with app logo + name + bell (no text), list view, hide-previews, Phone Link

## Phase 5 - Control app
- [ ] Slide order, behaviour rules, app lists, hotkeys, appearance, live sync
- [ ] Settings: drops per file (2 / 3 / 4 / by time), animation speed, exclude-apps

## Ideas (not committed)
- Text snip (offline OCR on a screenshot), paste stack, shelf quick actions (resize / convert), meeting mode (mic button when a call app runs)
- Start with Windows, release zip from GitHub Actions
