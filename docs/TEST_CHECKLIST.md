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
