# Everything to test (all builds since the home view)

Tick each box. If something is off, note which line.

## 1. Idle pill: nothing playing
- [ ] Clock and date show; nav icons are smaller in the compact home view
- [ ] Hover or click opens it; closing leaves no peeking text
- [ ] Bell and unread badge; notification banner appears and fades; DND (orange dot) works

## 2. Idle pill: music playing
- [ ] Spinning vinyl with album art label; four level bars follow the music in the album colour
- [ ] Pause (also from the keyboard): record winds down, small pause glyph over the centre, bars dim. Resume: spins up
- [ ] 30 min paused: back to clock and date
- [ ] Track change: title/artist roll up and out, new roll in; record whirls and the label swaps old art to new art mid-spin; glow pulses once in the new colour
- [ ] Glow colour follows the track on its own (no need to minimise/maximise), no blink on skip
- [ ] Change the song from outside the notch while idle (keyboard, other app): pill stays collapsed, no nav icons or expanded content
- [ ] Bell still shows on the music pill; "Copied" and battery toasts show over it
- [ ] Mic dot: green when an app is capturing, red when muted; sits on the record's upper-right edge; click it to mute / unmute

## 3. Lyrics
- [ ] Lyrics on (button on the music slide, or Ctrl+Alt+L with a toast): idle pill shows the current line
- [ ] Pill width follows each line (about 276-346 px) without jitter; very long lines split in two halves
- [ ] Glow breathes with the music and swells on each new line
- [ ] Lyrics panel opens to the right of the player; click a line to seek

## 4. Music slide (expanded)
- [ ] Shuffle, prev, play/pause, next, repeat
- [ ] Seek bar: click and drag, on Spotify and on YouTube
- [ ] Volume slider: speaker at the left end mutes / unmutes (returns to the old level); dragging works
- [ ] Album-colour glow behind the cover
- [ ] Click the song title: the playing app comes forward and the notch collapses (Spotify and a browser tab)
- [ ] Change track with the slide open: the cover flips like a card (new cover on the back), title/artist rise out and in, glow pulses

## 5. Hide / show
- [ ] Ctrl+Alt+I: pill tucks and fades, then gone; again: grows back in
- [ ] Press it twice quickly: no stuck half-hidden state

## 6. Shelf
- [ ] Drag PPT / DOCX / any file from Explorer, Outlook, a browser download, a chat app: all land on the shelf
- [ ] Removing a dropped mail attachment deletes its temp copy
- [ ] Shelf nav icon is filled when files are staged
- [ ] Snip, then Esc / click away / close the capture bar: "Waiting for your screenshot..." clears within about 3 s; clicking the scissors again also cancels
- [ ] A real snip still lands on the shelf

## 7. Clock and Timer slide
- [ ] Timer / Stopwatch switch; presets 5 / 10 / 25 / 45 m; +1 min; Reset; play / pause
- [ ] Click the digits (timer, not running), type 1 5 0 0, Enter: 15:00. Backspace, Esc, click-away behave
- [ ] Running: idle pill shows hourglass + countdown (stopwatch icon for the stopwatch); on the music pill a small mark sits by the bars; tapping it opens the slide
- [ ] Stopwatch mark is clearly bigger than the hourglass
- [ ] Clock nav icon stays a clean outline with a small green pulsing dot while a timer runs
- [ ] Time's up: music pauses, hourglass shakes, "Time's up" and +1s, +2s...; tap clears it; amber dot on the nav icon

## 8. Toasts
- [ ] Copy text: a badge pops in, the tick draws itself, a ring of light blooms, "Copied" slides in, then a grey peek of the copied text
- [ ] Copy an image: "Copied" with "Image WxH"
- [ ] Copy while music plays: badge is tinted with the album colour
- [ ] Battery alerts show (also with DND)

## 9. Fullscreen / presentations
- [ ] Fullscreen video: small bell appears for a notification and is clickable; glow still shows
- [ ] PowerPoint slideshow: notch goes dormant

## 10. Separate: notification listener test
Steps are in the chat and in spike/notiflistener/README.md.

## Round 11
- [ ] No square or colour leaking outside the pill corners (music pill, bell, timer)
- [ ] Expand and close the plain clock pill: only the clock shows, no tray count / timer / mic dot flashing in between
- [ ] Expand the music pill: no clock or tray count peeks
- [ ] Timer finishes: "Time's up" with nothing behind it; a notification during it waits (bell only)
- [ ] Copied toast: two lines, no overlap; image shows "Image · W×H"
- [ ] Mute: speaker folds into the slashed one, fill glides down; unmute reverses
- [ ] Clock icon: thin ring (green, amber when low), stopwatch ring sweeps each minute; no dot
- [ ] Shelf nav icon filled style is thinner and the tray shape reads; idle tray icon looks finer
- [ ] Notification glow takes the album colour while music plays, orange when nothing plays

## Round 12 - notifications (optional setup first)
1. Admin PowerShell: run `register.ps1` from the folder with mydock.exe; start mydock.exe from there; allow access.
2. Send yourself a WhatsApp/Phone Link/any toast: it shows in the notch (banner, bell count, list); click opens the app.
3. Same text from two apps appears once.
4. Add `"notifRules": ["<app lowercase>=bell"]` to config.json: no banner, still counted. `=mute`: nothing.
5. Without registering: mydock behaves as before, no errors.
6. Do NOT turn on Windows Do Not Disturb to test hiding: DND doesn't hide them from the listener (the notch honours its own DND).

## Round 13 - looks, Focus, shelf
1. Icons look crisp on the nav bar (zoom at 100% and 125%/150% scaling); the clock ring is white.
2. Drop a file on the shelf: the shelf nav icon and idle icon hop, fill white, idle shows the count; nav has no number. Both icons are the same drawing.
3. Clock slide: tap Timer / Stopwatch / Focus, the highlight glides. Layout has air; play button doesn't touch the chips.
4. Focus: press play. Digits count 25:00, dots show round 1. Skip jumps to the break (toast "Break - 5 min"). Reset goes to round 1.
5. During a focus block a notification arrives: no banner, bell count rises. In a break the banner comes back.
6. Set focusWorkMin to 1 in config.json to see a block end quickly: toast + soft beep and the next block starts by itself.
7. Home view (nothing playing) shows the battery chip only when charging or at 30% or less.
8. Ctrl+Alt+I hide, start a 1-minute timer, wait: the notch reappears with the alert.

## Round 14 - launcher
1. Alt+Space from any app: the notch stretches into a long bar, you can type at once. Alt+Space again / Esc closes.
2. Click the top-left magnifier on every slide (music, files, clock, control centre, home): same launcher.
3. Hide the notch (Ctrl+Alt+I), press Alt+Space: it appears, works, and tucks away again on close.
4. Click anywhere else on the desktop while it is open: it folds straight to the idle pill (not the music slide).
5. Type "a": more than 7 results; arrow down past the 7th: the list scrolls (top row leaves, new one enters at the bottom).
6. Type part of a document name: files from your PC show up after a short pause.
7. Type "8*": a calculator row appears at once; "8*9" gives 72; "5km in miles"; "calc" opens Calculator.
8. "sleep" + Enter puts the PC to sleep (save your work first!). "restart"/"shut down": first Enter only asks to confirm.
9. "timer 1", "stopwatch", "focus", "pause", "volume 30", "mute", "dnd".
10. Ctrl+Backspace deletes a word; Ctrl+Left/Right jump words.
11. Underglow under the pill (album colour while music plays).
12. Slide navigation: no jerk when landing; no icon shiver.
13. Shelf slide: the clipboard button moved right; the header still reads well.

## Rounds 14c-16b (everything since the last zip you tested)
1. **Launcher looks (14c/14e):** open it with nothing typed: no media controls under the bar, no clock showing through, the Spotify/recent tile highlight is a soft outlined tile (not a grey box).
2. **Typing lag (14d):** open the launcher and type "capstone" fast: letters appear immediately; icons pop in a moment later.
3. **Notification status (15):** right-click the notch: a line says "Reading notifications: on". If it says needs setup, click it (admin prompt, "Registered", restart mydock).
4. **Phone Link duplicates (15b):** with desktop WhatsApp and Phone Link both on, a message shows once. Clear one in Windows' notification centre: it disappears from the notch list. Sleep + wake, then send another: still arrives.
5. **Banner card (16/16b):** short message, very long message, group message: card shows logo, sender, up to 2 lines ending in "...". The clock is gone while the card shows and returns after. Try Preview = Full, Sender only, Hidden in the settings app (right-click -> Settings...).
6. **Quiet Phone Link (16):** with the WhatsApp window in front, a Phone Link copy only bumps the bell (no banner). With another app in front, it shows.
7. **Settings app (16):** the three switches save instantly and the notch reacts without restarting. Master switch off: notifications stop; on: they resume.
8. **Launcher files (16):** type a photo's name: thumbnail shows. Shift+Enter puts it on the shelf; right-click a result: Open / Add to shelf / Show in folder / Copy path.
9. **Per-app rules (17):** open the notification list, right-click a row: Show banners / Bell only / Mute for that app (checked = current), plus Remove this notification. Mute WhatsApp: nothing from it appears; switch back.
10. **Waiting notifications (17b):** leave a couple of notifications in Windows' notification centre, restart mydock: they appear in the notch list as read, with no banner and no bell count.
11. **Search upgrade (18):** "chorme", "code visual", "vsc", "ff", "spotfy": each finds the right app. Exact names still come first.
12. **Card over music (18):** with a song playing, a notification card shows no song text behind it, and Discord/Phone Link icons are correct (no yellow folder).
13. **File index + folders (19):** add a folder in the settings app (D:\\ games), search a file in it by name; download a PDF and search it at once; remove a folder and it stops appearing.
14. **Desktop-aware launch (19):** app open on this virtual desktop -> Enter brings it up; open only elsewhere -> starts here; Shift+Enter always a new window.
15. **Bell over lyrics (19b):** lyrics on, tap the bell: the notification list opens and the song position does not change.
16. **Web shortcuts (20):** `g cats`, `yt lofi`, `w tokyo`: first row says Search ... for ..., Enter opens it in the browser.
17. **Learning (20):** type "ch" -> launch Chrome 3 times; then "c" or "ch" puts Chrome first.
18. **Tab actions (20):** apps: new window / run as admin; files: add to shelf / show in folder / copy path. Chip shows, Enter runs it.
19. **Clipboard `>` (20):** copy three things, open the launcher, type `>`: they list; Enter pastes into the app you came from.
20. **Owner (20):** Show FPS prints `owner: ...`; check launcher > timer alert > toast > notification > music > clock order.

21. **Stacks (21):** send yourself 3 WhatsApp messages (or use Test notification 3×). Open the bell: one card with "+2"; tap it: the 3 unfold; tap again: folds.
22. **Hover buttons (21):** hover a card: bell-slash and ✕ appear. ✕ on a single removes it; ✕ on a stack removes all; check Windows' own notification centre is cleared too.
23. **Quiet (21):** bell-slash > Quiet for 1 hour; next message from that app has no banner but is in the list; "Quiet until tomorrow" the same.
24. **Banner right-click (21):** right-click a notification card in the notch: same menu.
25. **Clear all (21):** the header clear button empties the list and Windows' centre; scroll with many apps works.

26. **Control Center (22):** third slide. Drag the volume slider (PC volume follows), tap the speaker (mute). CPU/RAM numbers move about once a second.
27. **Tiles (22):** Mic shows white + slash when muted (Windows agrees). Silent stops banners. Awake: screen should not sleep. Snip starts the screenshot. Focus starts a focus block. Night / Wi-Fi / Bluetooth open the Windows pages, Lock locks, mydock opens the settings app.
28. **Game mode (22):** tap Game: Silent, Awake and Perf light up; tap again: your previous state comes back (check Windows power plan).
29. **Output (22):** tap Output with 2+ sound devices: it switches and the notch names the device. Tell me if it does nothing.
30. **Apps list (22):** tap the CPU/RAM numbers: 3 biggest open apps. Close then Sure? asks that app to close. Tap the numbers again to go back.
31. **Settings in the launcher (22b):** type wifi, bluetooth, display, battery, update, device manager: each shows a result that opens the right Windows page.
32. **Wi-Fi / Bluetooth switches (22b):** Bluetooth tile first (safer): on/off with a toast and the tile turns white/grey. Then Wi-Fi. If a tile just opens the Windows page, tell me, your PC blocked the switch.
33. **Open the playing app (23):** play something in Brave, open the Music slide, tap the song title: Brave comes forward. Same for Spotify in front, minimised, and closed to the tray.
34. **Two players (23):** play Spotify and something in Brave. Two pills show under the artist. Tap the other pill: the slide switches to it. Tap the play/pause glyph on a pill: only that player toggles.
35. **Takeover (23):** start the second player: the slide follows it automatically; pause both: pills stay, controls still work.
36. **Music slide timer (23):** settings app > Music slide > 2 min. Pause everything, wait 2 minutes: the slide steps aside to the clock. Play anything: it comes back. Never keeps it.
37. **Folder first (24):** type the name of a folder you have (like `study`): it is the first result, its newest files follow, no "Studio" apps. Enter opens the folder.
38. **Ranking (24):** type the start of an app name, then a typo of a long one ("chorme"): exact and starts-with first, typo only when nothing else matches.
39. **Labels (24):** each row has App / Folder / File / Setting / Control Panel / Command / Web on the right.
40. **Clipboard (24):** copy some text, type part of it in the launcher: it must NOT appear. Type `>` : history shows.
41. **Filters (24):** `pdf <word>`, `folder <word>`, `in:downloads <word>`: only that kind / place shows.
42. **Paste (24):** paste `github.com` or `https://example.com` : "Open link" is first, Enter opens it. Paste a file path (with or without quotes): Enter opens it. Type `notes.txt`: normal search.
43. **Speed (24):** tray > Show FPS, open the launcher and type: the search time shows. Tell me the number and how many names.
44. **Rows stay put (25):** type a word, move the selection with Down to a row, wait: the highlighted row must not jump when file results appear.
45. **Pin (25):** Tab on an app > Pin to start. Clear the text: it is first. Unpin from Tab or the settings app > Launcher.
46. **Browse (25):** search a folder, Tab > Browse folder. Right arrow into a subfolder, left arrow back, Esc out. Type to filter. Enter on a file opens it.
47. **Index (25):** quit and start mydock, search a file name right away: it should answer at once. (names.bin appears under %LOCALAPPDATA%\mydock.)
48. **Control Center (25):** slide shows volume + brightness sliders and two tile rows. Drag brightness (laptop). Tap Output: list of devices, pick one. Tap Power: toast shows the mode. Airplane: radios off, tap again: back. Captions/Cast/Project open the Windows ones.
49. **Game mode (25):** turn it on while plugged in: Windows Settings > Power mode shows Best performance, no new "Performance" plan in Choose a power plan. Off: your old mode returns.
50. **Settings app (25):** tabs work; reorder or switch off a slide and the notch follows at once; Clear history empties launcher recents.
51. **Settings look (26):** open mydock settings: sidebar with 6 pages, cards with rows. Click each page, scroll with the wheel on Launcher. Switches, Full/Sender only/Hidden, and the timer buttons all change and stick.
52. **Rules (26):** mute an app from a notification's right-click menu; it appears under Notifications > Per-app rules; the x removes it and the notch follows.
53. **Answers (27):** `5 km to mi` (3.1069 mi), `72 f in c` (22.2222 C), `time in tokyo`, `new york time`, `15% of 200` (30). Enter copies the answer. Normal searches like `timer 10` or `chrome` are unaffected.
54. **Control Center (28):** 12 tiles in two rows of six. Hotspot: tap on (toast "Mobile hotspot on"), tap off. Game: toast lists what it did.
55. **Silent (28):** open the notification list (tap the bell): a bell button left of the clear button toggles Do Not Disturb (orange dot on the notch), tap again to turn off.
56. **Disclaimer (28):** settings > Game mode lists what it turns on and what is restored.
57. **Convert (29):** type a Word file's name, Tab to "Convert to PDF": toast, PDF appears beside it and is selected in Explorer. Then a PDF: "Convert to Word" gives a .docx. Excel / PowerPoint to PDF too.
58. **Currency (29):** `100 usd in inr` shows a row at once; Enter fetches, toast shows the result and it is on the clipboard. Offline gives a message.
59. **Inside files (29):** type a word that is only inside a document: bottom row "Search inside files"; Enter lists the matches (`c: word`).
60. **Drag out (29):** pull a launcher file row onto the shelf / a chat window; a plain click still opens it.
61. **Banner text (29):** right-click a notification > "Banner shows the sender only" for that app, next banner from that app changes; "default" undoes it.
62. **Hotkeys (29):** settings > Hotkeys: set the launcher to Ctrl+Alt+Space, it works without restarting; Ctrl+Alt+M mutes the mic; Reset all restores.
63. **Hover (29b):** settings > General > Notch: turn "Open when you hover" on, rest the cursor on the idle notch (try with a non-browser app in front): it opens after the chosen delay. Tell me what happens in a browser too.
64. **Shelf convert (29b):** drop a .docx on the shelf, right-click > Convert to PDF: a PDF tile appears. A PNG > Convert to JPG; a PDF > Convert to JPG (first page); launcher: same three on a file row.
65. **Currency words (29c):** `100 us in inr`, `$50 to eur`, `20 dollars to rupees`: a Currency row shows; Enter gives the result.
66. **Top strip (29c):** with a browser in front, push the mouse to the very top edge, centre of the screen: hover (if enabled) or click opens the notch. Tabs elsewhere still click normally.
67. **Menu (29d):** Control Center > Output: the list stays open while you move to it and click; picking the other device switches it (toast "Sound: ..."). If it says Windows would not switch, tell me.
68. **Browser tabs (29d):** with your browser in front, clicking tabs under the idle notch works.
69. **Click through (29f):** in Brave and Firefox with music playing, click and right-click a tab that sits under the notch: it selects / shows the tab menu. Double-click, drag a tab: tell me if they feel off.
70. **Sliver (30):** Brave / Firefox / Chrome in front: the notch is a thin dark sliver at the top centre; every tab (including the ones right under it, apart from the sliver itself) clicks normally.
71. **Open (30):** hover on: rest on the sliver ~0.5 s, it opens. Hover off: rest ~0.5 s, it swells a bit, then click, it opens. Move away before the click: it thins again.
72. **Back (30):** close the notch (move away / click out): it returns to the sliver. A notification or toast in the browser shows the normal pill, then the sliver again. Switch to a non-browser app: the normal idle pill returns.
73. **Stacks (30d):** with 3+ notifications from one app: tap the card once, all messages show; tap the top message, the app opens; unfold again and tap the "-N" chip, it folds.
74. **Texts stay (30e):** have a friend send 4-5 different texts in a row: all of them are in the notification list (stacked under the app); none disappear when the next arrives or when you open the chat.

75. Open mydock settings: it opens on **Home** with the main switches.
77. Home: flip **Tray icon** off and the tray icon vanishes immediately; on brings it back.
78. Open a browser: the notch always shrinks to the sliver (there is no longer a switch for it).
79. Home: change a toggle (e.g. Open when you hover); the matching switch on its own page shows the same state.
80. Right-click the notch: no "Show FPS" or "Test notification" any more.
81. Open an app from the launcher, quit mydock, start it again: the launcher no longer lists it as recent. Open `%AppData%\mydock`: only `config.json` is there (and `%LocalAppData%\mydock\names.bin` is gone).
82. Launcher page in settings: the Privacy card says nothing is saved.
83. The exe files, the settings window and the taskbar show the new logo.
84. Run `installer\build-installer.ps1 -PfxPath <your.pfx>`: it ends with "Done: ...mydock-setup-1.0.0.exe". Right-click it > Properties > Digital Signatures lists your signature.
85. Run the installer: no admin prompt; mydock starts; Start Menu has "mydock" and "mydock settings". Sign out and in: mydock starts by itself (if the task was ticked).
86. Uninstall from Settings > Apps: mydock quits, the folder and `%AppData%\mydock` are removed.
87. Install with "Show other apps' notifications" ticked: one Windows permission prompt, then mydock starts and shows other apps' notifications (allow access if Windows asks). No PowerShell window is needed.
88. Uninstall: the package is removed too.
89. Set Windows display scale to 125 % (and 150 %), open mydock settings: the whole window is on screen, centred; scrolling reaches the bottom of every page.
90. With 10+ files on the shelf: wheel / two-finger swipe over the shelf scrolls it; the same gesture over the clipboard half (left) changes slide / does nothing as before.
91. Home > Updates > Check now: shows "You're up to date." (or "mydock vX is available." with a Download button that opens the Releases page). Turn Wi-Fi off first: "Could not reach GitHub".
92. Home > "Look for updates once a week" off: no automatic check. On: a check runs ~30 s after start, at most once per week.
93. Publish a release with a higher tag (e.g. v1.0.1): the tray menu shows "Download mydock v1.0.1" and a toast appears.
94. Toggle things in the Control Center slide (Wi-Fi, Bluetooth, hotspot, Game mode...) and also with music playing: the message that appears is never cut off.
95. Set Windows scale to 125 %, 150 %, 175 % (restart mydock each time): the idle pill and the open dock are centred on the screen, with text and icons as big (relative to Windows) as at 100 %. Clicks land on the right buttons.

96. Open a browser (sliver mode) with nothing playing: a pale white rim glows along the bottom of the thin pill, visible on a dark page.
97. Play music in the browser state: the glow turns to the album colour; skip a track: it swells briefly and settles. Pause: it eases back to white.
98. Get a notification while in the sliver: warm light (album colour if music plays). With Do Not Disturb on: no notification light.
99. Hover to open the pill from the sliver, and move away to close it, many times, with music playing: no squashed music slide flashes; content fades in/out smoothly.
100. Clicking browser tabs right under the sliver still works.
101. In a browser (thin pill), press Alt+Space: the launcher opens straight away from a normal-sized pill; the pill never disappears first.
102. Open Windows Settings (also maximised), File Explorer maximised, and switch between them quickly: the pill stays visible.
103. A real fullscreen game or F11 video still hides the pill / shows the mini pill as before.
104. In a browser: Alt+Space, then Alt+Space again (also Esc, and launching an app): the notch folds back to the thin browser pill every time.
