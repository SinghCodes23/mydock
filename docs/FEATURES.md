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
- [x] Clipboard: 20 items, images at full pixel size (PNG on disk, thumbnails in RAM, ~100 MB cap), pinning, click = paste into the app you were using, Ctrl+Alt+V opens the slide, exclude-apps list, pause button, never records password-manager copies (built, see "Clipboard rebuild")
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

## Notification app logo + click-to-open
- List rows show the source app's logo (unread = orange dot on the logo); clicking a row opens that app and marks it read.
- A new notification replaces the idle "mydock" label with its app logo + name for ~5 s (clickable, opens the app). Hover does not expand the pill during that time. Do Not Disturb shows no preview.
- `AddNotification(app, title, target)` is the entry point Phase 4 will call; `target` is an exe path or `shell:AppsFolder\<AUMID>`.
- Right-click "Test notification" cycles through Notepad, Paint, Explorer, Calculator and Task Manager so logos and clicks are real.

## Clipboard slide + split view (PR 1)
- Deck order: `Clipboard | Music | Control Centre | ...`. The old File Dock takeover and its tabs are gone; the shelf lives on the clipboard slide.
- The clipboard slide has three views: Clipboard-full, Split (clipboard left, shelf right) and Shelf-full. Swipe or wheel moves between them with an animation (the halves trade width).
- Files staged or dragged in: the notch opens on Shelf-full. Swiping out of it clears that priority, so the notch opens on Music afterwards. Staging another file re-arms it. Coming back to the clipboard slide with files shows the Split.
- When the last file leaves, the shelf half slides shut and the clipboard grows to fill the width (no jump to Music).
- On the shelf, the wheel/swipe scrolls the tiles first and changes view only at the end.
- Header: label per half, icon buttons Zip / Snip (scissors) / Clear. Clear clears the clipboard in the Clipboard view and the shelf in Split / Shelf views.
- Idle pill: a tray icon with a file-count badge while files are staged.

## Swipe, scroll and frame pacing
- One precise touchpad swipe = one step (Clipboard / Split / Shelf / next slide). The rest of that swipe and its inertia tail are ignored until the touchpad is quiet for 150 ms. A minimum travel (`kSwipeMin`) ignores accidental brushes.
- In Split, one swipe opens the full shelf. Tile scrolling only happens in Shelf-full.
- A flick on a long shelf scrolls it smoothly (1:1 with the fingers, then the system's inertia). A precise swipe still changes view. Tune `kFlickSpeed` / `kPadPx` in `NotchWindow.cpp`.
- A real mouse wheel: one step per notch (with a short gap), or one tile per notch on a long shelf.
- Frames are paced by the display: a pump thread sleeps on an event and, only while something animates, wakes the UI once per `DwmFlush` (60/144/165 Hz). Right-click > Show FPS prints the live rate and the last swipe's class/speed at the top of the open notch.

## Navigation rules (final for now)
- Touchpad: a horizontal swipe is exactly one step; a vertical two-finger swipe scrolls a long shelf (when it does not fit). After a step, swipes are ignored for 0.35 s. Leaving the Split takes 2.5x the normal swipe travel (it "holds").
- Shelf-full: swipe left = Split, swipe right = Music. Mouse wheel scrolls tiles; a fresh notch at either end moves on.
- After a scroll the shelf eases onto the nearest tile edge (magnet) when the glide ends.
- The bottom nav icons are clickable. Landing on the clipboard from elsewhere shows the Split when files are staged.
- The how-to hint under the shelf shows for ~4 s after files arrive or the shelf opens, and again while hovering the bottom strip.

## Notifications while files are staged
- The shelf keeps priority: a notification never changes the slide or the view. Collapsed: the idle pill grows ~34 DIP on each side (app logo left, bell right; the label and the files badge stay). Expanded: the bell + glow + count show on every slide, and the list opens over the shelf.

## Round 2 rules (input, preview, chip)
- Input is never starved by animation: the frame pump posts the next frame only after the UI finished the current one.
- Touchpad: horizontal swipe = one step (a fresh push or a reversal counts as a new swipe even inside the inertia tail; 80 ms lock; the Split holds 1.8x). Vertical swipe only scrolls a long shelf, never navigates.
- Mouse (detected through GetCurrentInputMessageSource, size heuristic as fallback): wheel = one step per notch (tiles on a long shelf, a fresh notch at either end moves on). Back / forward side buttons = one view left / right. Nav icons are clickable.
- Idle notification preview: 3 s, the pill widens, app logo on the left, bell on the right. Clickable from the first frame; hover waits 0.5 s before expanding so the logo can be clicked first.
- If the notch opens while a notification is unread, the logo glides to a chip left of the bell (newest unread only, 3 s, longer while hovered), then shrinks into the bell. Clicking the chip opens the app; header buttons slide left to make room.
- Idle pill with staged files is 16 px wider; the count is a badge on the tray icon's corner.
- Opening an app raises it even though the notch never takes focus (AttachThreadInput workaround).

## Round 3: one gesture rule, linear clipboard slide
- Every wheel/swipe device uses one rule: events < 0.10 s apart are one gesture and a gesture makes at most one step; its tail is discarded. A reversal or a much stronger push starts a new one. A mouse notch is exact (first event steps); a touchpad needs ~100 units of travel (x1.8 to leave the Split or the Shelf).
- Vertical touchpad swipes never navigate: they scroll a long shelf (Shelf view) or the notification list. Mouse wheel navigates (and scrolls tiles on a long shelf).
- Clipboard slide: Clipboard <-> Split <-> Shelf. The Shelf is the last stop with files staged: Music is reached from its nav icon (or when the shelf is empty). Leaving the shelf clears its priority, so the notch opens on Music next time.
- Notification list: vertical scrolls, a horizontal swipe closes it (marks read) and is used up; the next swipe navigates.
- Show FPS also prints the raw wheel event (amount, axis, device Windows reported, our verdict).
- Layout: tiles are 82 DIP tall, the scroll line and hint moved up, clipboard rows are 21 DIP apart, so nothing touches the nav icons.
- A cursor resting on the pill now starts the hover timer after the context menu closes and when a preview widens the pill (no mouse move is generated in those cases).
- Dragging files out uses SHDoDragDrop, so the shell draws the real thumbnails with a count badge.

## Round 4

- Shelf -> Music: from the shelf a fresh, heavy right-to-left swipe (1.8x the normal travel) goes on to Music. The tail of the swipe that arrived at the shelf is ignored for 0.6 s, so the shelf still holds.
- Hover: the top-edge strip now also opens the notch while the pill is click-through (browser in front), and a stale "hover armed" flag expires after 1.5 s so hover can never stay dead.

## Split view PR 2

- Fading previews: the clipboard cards melt into the pill towards the split, the shelf's edge facing the clipboard fades, and shelf tiles fade at the edges they scroll under (only while there is more to scroll).
- Select button (checkbox icon) left of Zip in the shelf header. On: a click toggles a tile, tiles show a checkbox instead of the remove button, the header says "Select files" / "N selected". Zip and drag-out use the selection as before. Turns off by itself when the shelf empties.
- Drag thumbnail with count badge: already done by SHDoDragDrop (round 3).
- Select button: turning it off now deselects everything.
- Select button is hidden while the shelf is empty.

## Clipboard rebuild

- History of 20 items, text or image. Pinned items sit on top (max 10) and survive Clear; the newest copy goes below them.
- Images: any copied picture (when there is no text with it) is encoded to a full-size PNG in `%TEMP%\mydock\Clip_*.png` on a worker thread, a 96x56 thumbnail stays in RAM. PNGs are capped at 100 MB (oldest unpinned go first) and are deleted on quit and at the next start. The same picture copied again just rises to the top.
- Text longer than 20000 characters is not recorded (never cut in half, because a click now pastes it).
- Click a row: it goes back on the clipboard and Ctrl+V is sent to the app that was in front; the notch closes. Hold Shift to keep it open. If nothing was in front the row just says "Copied". Pin button on the right of each row (shown on hover).
- Pause button next to the "Clipboard" title (hidden when the half is narrow): pauses recording until clicked again or until mydock restarts.
- Never recorded: copies with the password-manager opt-out marker, copies from the apps in `clipExcludeExes` (config, default list of password managers), and anything while paused.
- Ctrl+Alt+V (config key `clipboardHotkey`) opens the notch on the clipboard slide; pressing it again closes. Opened this way it closes by itself after 8 s if the cursor is not on it.
- The list scrolls vertically (touchpad swipe, mouse wheel) with fading top and bottom edges.
- Master Control notes: `docs/CONTROL.md`.
- One selection style: Ctrl+click and the rubber-band selection switch the Select mode (checkboxes) on, same as the Select button.

## Black right-click menu
- The right-click menu is owner-drawn: matte black like the notch, soft rounded highlight, tick for checked items, grey for disabled. The process is also switched to the dark menu frame (uxtheme ordinal 135/136, skipped if missing). All future menus (clipboard / shelf items) reuse this.

## Right-click menus (black, same style)

- **Clipboard row**: Paste, Copy, Pin to top / Unpin, Send to shelf (images only), Delete, Don't record <app>. "Don't record" adds the app to `clipExcludeExes` in the config, removes what it already copied and saves. "Paste as plain text" is not needed: the history only keeps plain text, so every paste is plain.
- **Shelf tile**: Open, Show in folder, Copy path, Zip... (or "Zip N selected..."), Rename (zip tiles), Remove from shelf (or "Remove N from shelf"). Like Explorer, right-clicking an unselected tile selects it first; a tile inside a selection acts on the whole selection.
- Empty space still opens the general menu (Do Not Disturb, Show FPS, Test notification...).
- Each clipboard entry now remembers the app that copied it (`src`).
- Menus lose Windows' light outline: a thread hook sets the DWM border colour to none on every menu window and clips it 1 px inside (rounded).

## Animation engine (Phase 2.2a, Motion Lab numbers applied)

- Expand: spring k 510, c 55 (damping 1.218, no bounce). Collapse: k 520, c 46 (1.009). Slide and split/shelf view: k 370, c 38 (0.988). Tile landing (k 200, c 16) and the drop ripple (250 ms, strength 0.1) were already in.
- Content delay 90 ms: when the notch opens the pill starts to grow at once and the content fades in 90 ms later (over 140 ms).
- The widening idle preview uses the collapse numbers, so its two sides move together with the pill.
- Menus: corners are rounded to the Windows 11 radius (8 DIP, scaled by DPI).

## Own popup menu (replaces the system menu)

The Windows menu kept drawing its light 1 px frame and square corners. All right-click menus now use `PopupMenu.cpp`: a layered popup drawn with Direct2D, matte black, 8 DIP rounded corners with anti-aliasing, no frame, no outline, short fade-in. It never takes focus (the app in front stays in front), flips left/up near screen edges, and works with the mouse and Up / Down / Enter / Esc. A click anywhere else closes it.

## Clipboard panel (replaces the split view)

- The split view and its three views are gone. The first slide is now **Files** (the shelf, full width, id still `clipboard` in the config; nav icon = tray box).
- The clipboard is a **panel over the Files slide**, opened by the clipboard icon at the **top left** of that slide (the other slides keep their top-left for the launcher later). It fades in like the notification list and closes with the same icon, Esc, a horizontal swipe (which only closes it), a click-to-paste, or when the notch collapses.
- The panel header has the title, the pause button and Clear (clipboard). Select / Zip / Snip belong to the shelf and are hidden while the panel is open. Rows, pins, menus and scrolling work as before, now at the full width.
- Opening the notification list closes the panel and the other way round. Dropping files or a finished zip / snip closes the panel and shows the shelf.
- Ctrl+Alt+V opens the notch on Files with the panel open; pressing it again closes the notch.
- Opening the notch still lands on Music; the Files slide is one swipe to the left of it.
- Navigation is one slide per swipe everywhere now: the split/shelf magnets and the heavy swipe are removed. A long shelf scrolls by touchpad or wheel; at its ends the wheel does not navigate.
- Leftovers to remove later (inert now): the `Deck()` split regions and the `view_` plumbing, the clipboard-half code path in `DrawDock` that the panel reuses at view 0.

## Pill states, part 1 (Phase 2.3)

- **Idle clock**: the idle pill shows the time (24 h, `clock24h`) instead of the name (`idleClock`). Every character has a fixed cell, so nothing shifts; when a digit changes it rolls (old digit up and out, new one rises from below, 380 ms). One timer aimed at the next minute: no polling. Also refreshed after sleep or a clock change.
- **Tray icon** (`trayIcon`, always present): left click = Hide for now / Show; right click = the menu. It comes back by itself when Explorer restarts.
- **Hide for now**: in the tray menu and the notch menu. The window hides and the renderer is released, like when a game is in front, until you show it from the tray icon.
- **Do Not Disturb timers**: 30 minutes, 1 hour, until tomorrow (08:00) or until turned off; the menu shows "until HH:MM" while one runs. One timer per DND, no polling.
- The popup menu now also closes on a click anywhere else, even outside our windows (mouse hook while it is open).
