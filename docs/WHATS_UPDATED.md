# Version 1.2.0 = Rounds 36, 36b, 36c below

## Round 36c: the browser pill comes back after the launcher

Closing the launcher (Alt+Space again) left the notch at its normal size in a browser. The thin pill was held back while the launcher was still fading out, and nothing asked for it again afterwards. It now returns as soon as the fade ends.

## Round 36b: Alt+Space on the browser pill, and the pill vanishing in Settings

- **Opens at once from the sliver.** Opening from the thin browser pill (Alt+Space, hover or click) now starts growing from a normal idle pill instead of from a 5 px sliver, so it no longer creeps out of nothing.
- **Fullscreen detection is stricter.** A maximised window (Windows Settings, File Explorer, apps with an auto-hidden taskbar) is no longer taken for a fullscreen app, which was what hid the pill. Only real fullscreen counts, and an unlisted app must stay fullscreen for about half a second before the pill hides, so switching windows no longer blanks it for a moment. Listed games and exclusive-fullscreen games still react immediately.

## Round 36: light on the browser pill, and no more "bad glance"

- **Glow on the thin browser pill.** The sliver now has a soft light along its bottom edge. With music playing it takes the album colour (and swells briefly when the song changes); with nothing playing it is a pale white rim so the pill stays visible on dark pages. A new notification lights it warm orange (or the album colour while music plays); under Do Not Disturb the notification part stays off. The light is drawn inside the pill only, so clicks on browser tabs are not affected. The sliver is also 1 px thicker.
- **No music flash while opening or closing.** The pill's contents (music, clock, icons) now fade in only once the pill is tall enough to hold them, and fade out as it shrinks; the sliver's light hands over to them smoothly. Before, a half-grown pill could show a squashed music slide for a few frames.

## Round 35: the notch at 125 % / 150 % / 175 % screen scale

Found from your screenshots: the notch window was the right (bigger) size, but its drawing was not scaled, so the pill and its text were drawn at 100 % size and ended up left of centre and too small. The drawing is now scaled to the screen's DPI, so the notch looks the same size relative to Windows at any scale and sits centred.

## Round 34b: feedback messages fit

The little message pill (for example "Bluetooth on", "Do Not Disturb off", "Converting to PDF...") now measures its text and grows until the whole message is visible, up to a sensible maximum, also over the music pill. Before, it grew by a fixed amount and longer messages were cut off.

## Round 34: shelf-aware scrolling and weekly update check

- **Shelf scrolling follows the pointer.** With files on the shelf, the mouse wheel and touchpad scroll the shelf only while the pointer is over it. Anywhere else on the notch they navigate between slides as before.
- **Update check, once a week.** About 30 seconds after start mydock asks GitHub for the newest release (at most once every 7 days, and only if "Look for updates once a week" is on in Home). If it is newer you get a short message and a tray entry "Download mydock vX": it opens the Releases page. Nothing is installed automatically, nothing is sent except the request itself, and only the date of the last check and the newest tag are remembered. Home also has a **Check now** button.
- Not possible: showing "up next" for music. Windows gives apps only the current track, never the queue.

## Round 33: settings window on scaled screens

The settings window is now sized for the screen it opens on (125 %, 150 %...) and never taller or wider than that screen's usable area, centred, and it follows the scale when moved between screens. Before, on a scaled laptop screen the bottom half could fall off the screen.

## Round 32b: one-click everything

- `installer\Build installer.bat`: double-click, pick your .pfx in a file dialog, type the password; it builds, signs and packs the installer.
- The installer now has a tick-box "Show other apps' notifications": it trusts your certificate and registers the signed package (one normal Windows permission prompt, no PowerShell, no Windows SDK needed on the user's PC). Only in signed builds.
- The tray's "Set up notification reading" uses the same package when it is installed.

## Round 32: logo and installer

- New app logo (`assets/mydock.png`, `assets/mydock.ico`): black rounded square, white notch, a small music card. Used as the icon of `mydock.exe`, `mydock_control.exe`, the settings window and the installer (and the package logos in `package/Assets`).
- Installer (`installer/`): Inno Setup script, per-user (no admin), Start Menu shortcuts, optional "start with Windows", clean uninstall that also removes settings. `installer/build-installer.ps1` builds Release, signs the exes and the installer with your .pfx (a .pfx, or the mydock-dev certificate already in Windows), and packs `installer/output/mydock-setup-1.0.0.exe`.
- The .pfx is never copied, stored or packed; `*.pfx` and `installer/output/` are git-ignored.

## Round 31b: privacy clean-up

- mydock now keeps nothing about you on disk. What you open and type in the launcher (recents and what it learned) lives in memory only, and the saved file-name list is gone: it is rebuilt in memory at each start (older copies are deleted automatically).
- Only your settings are saved (`config.json`: switches, hotkeys, folders, pins, rules).
- Removed the test entries ("Show FPS", "Test notification") and the diagnostic logs; old log files are deleted on start.
- Signing keys (`*.pfx`) stay out of git and out of releases.

## Round 31: master control Home page

The settings app now opens on a new **Home** page (top of the sidebar):
- **Everything at a glance**: the main switches in one place (notifications, hover to open, idle time, step aside for games/fullscreen video, Game mode best performance, tray icon). They apply to the running notch at once.
- **Shortcuts**: your current hotkeys, with a button to the Hotkeys page.
- **Files**: open the settings folder.
- The "browser click-through" switch is gone: browsers always get the small sliver. Tray icon on/off and the game rule now apply live (they used to need a restart).

# Round 30e (earlier texts no longer vanish)
- **Cause:** chat apps replace their Windows toast with the newest message. Windows reports the old toast as "removed", and mydock deleted it from its list too, so a friend's earlier texts disappeared as the next one came.
- **Now:** a toast that Windows removes is only marked **read** in mydock and **stays in the list** until you dismiss it there (x, Clear, or the app's "Clear all from..."). Stacks keep every message.
- Other rules that can hide a message (unchanged): the *same text twice within 8 s* shows once; after *more than 4 in 2.5 s* the rest only ring the bell (no banner); a **muted app** (right-click > mute) shows nothing; a Phone Link copy of a message the desktop app already showed is dropped.

# Round 30d (notification stacks)
- A stack of messages from one app (e.g. WhatsApp, 4 messages): tap it **once to unfold and see every message**. Once it is unfolded, tapping the **top message opens the app** (before, it only folded the stack back up). To fold it again, tap the **"-4" chip** at the bottom right of the top card (it shows "+3" while folded).
- Every message in an unfolded stack opens its app when tapped.
- Windows only tells mydock which *app* a notification came from, not which chat, so tapping opens the app, not the exact conversation.

# Round 30c
- **Alt+F4 no longer quits mydock.** With the notch open (or the launcher), Alt+F4 now just closes it. Quit is in the tray icon / right-click menu.

# Round 30 (browser: the notch becomes a thin sliver)
- **No more click-through tricks in browsers.** While a browser is in front and the notch has nothing to show, it shrinks to a **thin sliver at the top-centre edge** (about 60 x 4). Everything around it, including every tab, is plain clickable, because the window is trimmed to the sliver.
- **Opening it:** rest the cursor on the sliver for about half a second.
  - "Open when you hover" **on**: it opens.
  - "Open when you hover" **off**: it **swells a little** (the signal that the next click will open it); click it to open. Move away and it goes thin again. A click before it has swelled does nothing.
- Notifications, toasts, the timer alert and drags still show the normal pill, then it goes back to the sliver. Full-screen video keeps the old behaviour (hidden, top-edge strip).
- Removed in browsers: the see-through ghost pill and the extra top-edge strip.
- The sliver is drawn as a **plain black pill** (the music pill's text and album colours no longer show through it).

# Round 29h (fix: dead zone around the notch)
- Round 29f/29g reset the notch's pill-shaped hit region to "the whole invisible window" after handing a click through, so tabs left, right and below the notch stopped working. It now puts the pill-shaped region back every time, and the hole is not overwritten while a click is passing through.

# Round 29g (click through, sturdier)
- A system-wide mouse watcher now runs **only while the notch is in its see-through browser/video state**. Before Windows decides who gets a press, a press inside the notch window opens an empty hole in it, so the click goes straight to the tab (or page) underneath; the hole closes once the button is up. This no longer depends on how Windows routes the click. Nothing is recorded or stored: it only checks "is the press inside the notch window".

# Round 29f (click through the notch in browsers)
- In Brave / Firefox (and any listed browser) the idle notch was see-through but still swallowed the click, so a tab under it could not be clicked. Now, if a click reaches the notch while it is in that see-through state, it opens a hole in itself, replays the click on the window underneath (your tab), and closes the hole once the button is released. Left, right and middle clicks. Opening the notch there is done with the strip at the top edge of the screen.

# Round 29e (sound device switching)
- The Output switch said "Windows would not switch the sound device" (and the toast text was cut off). Now: it only needs the main (console) role to succeed, tries the older Windows interface too if the first is refused, and the failure toast is short and shows Windows' error code, e.g. "Could not switch (80070057)".

# Round 29d (menus no longer collapse the notch, more browsers)
- **The notch collapsed while a menu (Output devices, tile menus, notification menu) was open**, so you could not pick. Fixed: it stays open while a menu shows, and collapses afterwards only if the pointer has left it.
- **More browsers are click-through:** Opera / Opera GX, Vivaldi, Arc, Comet, Dia, Chromium, Thorium, Waterfox, LibreWolf, Floorp, DuckDuckGo, Iron, Yandex, Maxthon were added to Chrome, Edge, Brave, Firefox, Zen. An older saved list no longer hides the new ones. If your browser still blocks its tabs, tell me its exe name (Task Manager > Details).

# Round 29c (currency words, easier top-edge strip)
- **Currency understands words:** `100 us in inr`, `50 dollars to rupees`, `$100 to inr`, `20 euro to pound`, `10 aed to usd` all work (still only fetches the rate when you press Enter).
- **Browser / full-screen video:** the pill stays click-through so your tabs work. The thin strip at the top-centre of the screen (hover to open, click to open) is now 3 dip tall instead of 1 px, so it is easy to land on. With "Open when you hover" on (settings > General > Notch) resting on it opens the notch; clicking it opens at once.

# Round 29b (convert on the shelf, JPG, hover setting)
- **Convert on the shelf too:** right-click a shelf tile > Convert to PDF / Word / JPG. The result is added to the shelf (the launcher version still saves beside the file and shows it in Explorer).
- **JPG:** pictures (PNG, BMP, GIF, TIFF, HEIC, WebP; transparent areas become white), a PDF's first page, and the first page of Word / Excel / PowerPoint files. PDF pages use Windows' own PDF renderer (new file `PdfImage.cpp`).
- **Hover to expand:** it did not open for you, and I could not find a fault in the code by reading, so the settings app (General > Notch) now has **Open when you hover** with a rest-time choice, and the notch now picks the change up at once. If it still does not open with the toggle on, tell me which app is in front when you hover (browsers and full-screen video use a thin strip at the top instead of the pill).

# Round 29 (convert files, currency, content search, drag files out, per-app banner text, hotkeys page)
- **Convert files** (launcher: pick a file, Tab or right-click): **Convert to PDF** for Word / text / RTF / Excel / CSV / PowerPoint files, **Convert to Word** for PDFs (and older Word / RTF / text). It uses the Microsoft Office installed on your PC (nothing bundled), saves next to the original (never overwrites: "name (2).pdf"), shows a toast and selects the new file in Explorer. No Office = a clear "not installed" message.
- **Currency:** type `100 usd in inr` (also `5eur to gbp`). The row appears instantly; the rate is fetched **only when you press Enter** (one small request, cached 6 hours), copied and shown in a toast.
- **Search inside files:** when you type 3+ letters a last row "Search inside files for ..." appears. Enter turns the box into `c: words` and lists files whose *text* matches (Windows Search, indexed folders only). You can also type `c: words` yourself.
- **Drag a result out:** press and pull a file/folder row in the launcher to drag it onto the shelf, into a chat, a mail, Explorer. A plain click still opens it.
- **Banner text per app:** right-click a notification: *sender and message / sender only / just the logo / default* for that app.
- **Hotkeys page** in the settings app: click a shortcut, press the keys (Esc cancels, Backspace turns it off, Reset all). Applies at once. The **mic mute hotkey (Ctrl+Alt+M)** now actually works (it was in the config but never registered).
- Not built: quick reply (Windows gives other apps' notifications no reply API) and a calendar "next up" peek (needs calendar access that unpackaged apps do not get). Hover-to-expand already exists (setting `expandOnHover`). Clicking a banner opens the app, not the exact chat (Windows does not tell us which chat).

# Round 28 (Control Center trimmed, hotspot, Silent moved)
- **Mobile hotspot tile** (Hotspot): shares this PC's internet connection. If Windows will not allow it, it opens the Windows hotspot page. Dim when there is no connection / no hotspot support.
- **Fewer tiles (12, two rows of six, a bit wider):** Mic, Game, Awake, Wi-Fi, Bluetooth, Hotspot / Airplane, Output, Battery, Captions, Cast, Apps.
  - **Silent** removed from the Control Center. It is now a bell button at the top of the **notification list** (next to the clear button); right-click still has it too.
  - **Power** removed: Game mode now covers performance (Best performance while plugged in). The old separate **Project** tile is gone too (Win+P is one keypress); **Cast** is Win+K.
- **Game mode disclaimer** in the settings app (Game mode page) lists exactly what it turns on and what is restored when you turn it off; the toast says it as well.

# Round 27b (lyrics out of order)
- The player's clock can report a time slightly older than the one the notch had counted, which made the lyric line step back and then forward again. A step back of under 2 seconds is now treated as that jitter and the line stays; a real rewind or seek still works.

# Round 27 (launcher answers)
Type these into the launcher; the answer is the top row, Enter copies it. All computed on your PC, nothing is fetched.
- **Units:** `5 km to mi`, `72 f in c`, `10 lbs to kg`, `2 gb to mb`, `3 hours to min`, `1 acre to m2`. Length, weight, volume, speed, data, time, area, temperature.
- **Time elsewhere:** `time in tokyo`, `tokyo time`, `time pst`, `time in new york` (about 150 cities / zone names). Shows the time, the date there and how many hours ahead or behind you it is.
- **Percent:** `15% of 200`.
- Currency (needs internet rates) and content search on request are next; dragging a launcher result onto the shelf too.

# Round 26 (settings app redesign)
- mydock_control.exe now has a sidebar (General, Notifications, Launcher, Slides, Music, Game mode) and a scrolling page of grouped cards: each row has a title and a one-line explanation on the left and its control (switch, segmented choice, button) on the right. Mouse wheel scrolls. Still white-only, still saves instantly.
- New: **Per-app notification rules** are listed (Muted / Bell only) with a remove button; "Open folder" for the settings file.
- All earlier options moved into their pages (launcher folders and pinned apps, slide order, Music timer, Game mode performance, clock options).

# Round 25c (build fix)
- Settings app (control/main.cpp): a helper was named `small`, which Windows headers define as `char` (the C3530 / C2440 errors). Renamed.

# Round 25b (idle lyrics stuck too high)
- The idle pill's lyric line rolls in over about a third of a second, but nothing kept the screen redrawing until that finished, so now and then it froze half-way, sitting too high. It now keeps drawing until the roll is done.

# Round 25 (launcher batch B, Control Center layout, Game mode, settings app)
**Launcher**
- **Rows stay put:** when file results arrive late, the row you are on keeps its place (no more jumping under the mouse).
- **Pinned apps:** Tab on an app > "Pin to start". Pinned apps come first on the empty launcher. Unpin the same way, or from the settings app.
- **Browse a folder:** Tab on a folder > "Browse folder" (or select it and press the right arrow). You see its contents (folders first, then newest files; typing filters). Enter opens, right arrow goes in, left arrow / Backspace on empty goes up, Esc leaves. The first row shows where you are.
- **Saved name index:** the file/folder name list is saved to `%LOCALAPPDATA%\mydock\names.bin` (names only, valid 6 hours, only for the same folders), so the first search after starting is instant. Delete the file any time to turn it off for that run.

**Control Center (new layout)**
- Two sliders: volume, then **brightness** (laptop screens; on a desktop PC that spot keeps the CPU/RAM bars). Then two rows of tiles:
  Mic, Silent, Game, Awake, Wi-Fi, Bluetooth, **Airplane** (all radios off / back on) / **Output** (list of sound devices, pick one), **Power** (Windows power mode: Balanced > Better > Best > Eco), **Battery** (% and charging; tap opens battery settings), **Captions** (Win+Ctrl+L), **Cast** (Win+K), **Project** (Win+P), Apps.
- Removed (they duplicate other things): Snip, Focus, Night, Lock, mydock. CPU/RAM numbers are now at the top of the Apps list.

**Game mode**
- No more "Performance" power plan. It silences the notch, keeps the PC awake and, only while plugged in, switches Windows to its **Best performance** mode, and puts your old mode back when you turn it off. The toast says "notch silent". Turn the performance part off in the settings app > General.

**Settings app (mydock_control.exe) now has tabs:** Notifications / Launcher (search folders, pinned apps, clear history) / Slides (on-off, order, Music slide timer) / General (Game mode performance, 24-hour clock, idle pill time).

# Round 24d (launcher: Control Panel items open, bigger catalogue)
- **Fix:** "Choose a power plan" (and the other classic Control Panel items) did nothing because a bare `.cpl` file can not be started directly. They now open through `control.exe`, with a second route if that fails. Tools (`.msc`, `.exe`) that fail to start get a second try too.
- **Bigger catalogue (about 40 more):** Event Viewer, Computer Management, Task Scheduler, Registry Editor, Resource Monitor, System Information, Disk Cleanup, Windows Security, Remote Desktop, Fonts, Windows features, sign-in options, clipboard, multitasking, troubleshoot, recovery, activation, proxy, graphics settings, lock screen, USB, nearby sharing, location and more.
- Still to come from batch B: name index saved to disk, pinned apps, Tab into a folder, rows that never shift under the mouse.

# Round 24c (launcher: Control Panel tasks, no junk files)
- "choose a power plan" now finds the real Control Panel page (labelled Control Panel). Also added: uninstall a program, network connections, system properties, classic sound, mouse, date and time, internet options, firewall, region. The full catalogue is still planned for the next batch.
- Fixed settings titles never matching when you typed the whole title (they were compared with capitals).
- Files whose name does not really match what you typed (the stray `aten_interned_strings.h`) no longer show.

# Round 24b (build fix)
- MediaSession.cpp: added the WinRT collections header (the "consume_Windows_Foundation_Collections_IIterable ... before it is defined" errors).

# Round 24 (launcher, first batch)
- **Smarter ranking:** an exact match always wins, then names that start with what you typed, then a word that starts with it, then anywhere inside. Typo guessing is last and stricter: short words (under 6 letters) are never guessed, so "study" no longer shows "Studio". Typo/loose app matches only appear when nothing matches properly.
- **Folders first:** a folder named exactly what you typed (like `study`) is the top result, followed by its 3 newest files. Folders and files are ranked together with apps, at most 3 folders and 4 files.
- **Less clutter:** things in Downloads rank lower (installers and zips lower still), Desktop and Documents a little higher. Files and folders you open come up next time (like apps).
- **Clipboard** history now shows only after `>`, no longer mixed into normal search.
- **Labels:** every row has a small label on the right: App, Folder, File, Setting, Control Panel, Command, Web.
- **Filters:** `pdf study`, `folder study`, `in:downloads study` (also `docx`, `png`, `zip` ... and `in:desktop`). Words after the filter are the search.
- **Paste a link or path:** `github.com/x`, `https://...`, `www....` opens the page; `C:\folder\file.txt`, a path copied with "Copy as path", or `file:///...` opens the file or folder. `notes.txt` and `v1.2` are still ordinary searches. Nothing is fetched.
- **Timing readout:** tray menu > Show FPS now also shows "search x ms, N names" while the launcher is open.
- Not in this batch yet: rows never shifting under your mouse when file results arrive late; the full Control Panel list; saving the index to disk; pinned apps.
- **Merged your AppFront.cpp:** your version (it picks the exact browser tab playing the song through UI Automation, with a Ctrl+PageDown fallback, and recognises Firefox) replaces mine unchanged.
- Test: see checklist 37-43.

# Round 23 (the player)
- **Tap the title to open the playing app:** now works for Brave (and Chrome, Edge, Firefox, Opera, Vivaldi) by matching the window's own app id, the program name, or a loose match, and picks the window whose title has the song when several are open. If the app has no window (Spotify hidden in the tray), it is started again, which makes the running copy show itself. Store apps that are not running open by their id.
- **Several players at once:** when two or more apps have something loaded (Spotify and Brave, say), small pills appear under the artist: one per player. Tap a pill to show that player; tap the little play/pause glyph on a pill to play/pause that player without switching. When something new starts playing it takes over by itself, as before.
- **Music slide timer:** the Music slide used to step aside after 30 minutes. Now it steps aside after **everything** is paused for the time you choose in the settings app (new "Music slide" card: 2 / 5 / 10 / 30 min / Never; default 10). If any player is still playing the timer never starts.
- Test: see checklist 33-36.

# Round 22c (build fix)
- Fixed the build error in SysControl.cpp (a Windows header needed `propkey.h` first). If you also see "remove(mydock.exe): Access is denied", mydock is still running: quit it from the tray first, then build.

# Round 22b (launcher settings, real Wi-Fi / Bluetooth switches)
- **Launcher finds Windows settings:** type "wifi", "bluetooth", "display", "brightness", "night light", "sound", "battery", "power", "storage", "apps", "startup", "update", "wallpaper", "dark mode", "taskbar", "vpn", "hotspot", "mouse", "touchpad", "keyboard", "language", "time", "privacy", "about", "game mode", "accessibility" ... and Enter opens that page. Also Device Manager, Disk Management, Services, Control Panel, Power options, System properties, Task Manager.
- **Wi-Fi and Bluetooth on/off:** the two tiles on the Control Center slide are real switches now (solid white = on), and the launcher has "Turn Wi-Fi on / off" and "Turn Bluetooth on / off" (type "wifi" or "bluetooth"). It uses Windows' radio switch on a background thread. If your PC does not allow it (or has no such radio), the tile opens the Windows page instead, so nothing is lost.
- Test: tap the Wi-Fi tile (your connection should drop and come back on the second tap, careful if you are using it to talk to me), the Bluetooth tile, and type "display" in the launcher.

# Round 22 (Control Center slide, everything on one slide)
- **Volume:** system speaker slider (drag or click, % at the right); tap the speaker icon to mute.
- **Live numbers:** CPU and RAM with thin bars. Tap them (or the Apps tile) to swap the tiles for the 3 open apps using the most memory; tap Close, then "Sure?" within 3 seconds, and the app is asked to close (it may ask to save). Nothing is killed.
- **14 tiles in two rows:**
  - Mic (white + slash when muted), Silent (Do Not Disturb), **Game** (one tap: silent + keep awake + High performance power plan; turning it off puts back what you had), Awake (keeps screen/PC from sleeping), Output (cycles your sound devices and tells you which), Perf (Balanced / High performance), Snip (screenshot).
  - Focus (starts a focus block), Night (opens Night light settings), Wi-Fi and Bluetooth (open the Windows pages), Lock, Apps (memory list), mydock (opens the settings app).
- It only reads anything while this slide is open (its own 1-second timer, which stops when you leave it).
- Honest limits: the Output tile uses Windows' unofficial sound-switch interface (what every sound switcher uses), so test it on your PC; Perf needs a High performance plan (some laptops do not have one, you get a message); no free-RAM magic button (it does not really help), no GPU % or brightness yet.

# Round 21d (notification card polish)
- **Bell on the card:** the bell (with the unread count beside it) now sits on the card's top right and swings, in front of everything.
- **Glow:** the notification light now centres behind that bell and is stronger and wider on the card, so you can see it on the dark background.
- **Logo:** the app logo no longer swells with the card. It stays small (22 px, no plate) and all the extra room goes to the words; the card is also a little shorter (64 px full preview, 48 px sender only) and the text starts closer to the logo.
- **Stack count:** the +N / -N pill in the notification list is much smaller and quieter.

# Round 21c (lyrics in the idle pill)
- The pill now grows wider for long lyric lines (up to 404 px instead of 346). Beyond that the words fill the first line to the end and the rest continues on the second line (no more cutting at the middle). A second line that is still too long ends in "...".
- Test: play a song with lyrics, leave the notch collapsed, watch short and long lines.

# Round 21b
- Fixed: the notification card showed only the app logo (no sender or message text) because the card's own height was being counted as the pill "opening". Text now appears in Full preview and Sender only.

# Round 21 (notification centre redesign)
- **Stacks:** several notifications from the same app fold into one card (newest on top, two card edges peeking behind, a "+N" pill). Tap it to open the stack, tap again ("− N") to fold it. Opening a stack marks it read.
- **Each row:** app icon with a white dot while unread, sender, one-line preview, and how long ago ("now", "5m", "2h", "1d").
- **Hover a row:** a bell-with-slash (quiet) and an ✕ (dismiss) appear. ✕ on a stack clears the whole stack. Dismissing also clears it from Windows' own notification centre. The header's clear button now clears Windows' too.
- **Quiet:** the bell-slash (or right-click a row, or right-click the banner card) opens: Show banners / Bell only / Quiet for 1 hour / Quiet until tomorrow (8:00) / Mute / Clear all from this app / Remove this one. Quiet = no banner, still collected in the list; it switches itself off when time is up.
- The list is taller now (room for 3+ cards) and scrolls by card.
- Test: see checklist 21–25.

