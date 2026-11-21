# Master Control Centre: settings and toggles collected so far

Everything here is a switch, a number or a list the control app (`mydock_control.exe`) should expose.
Each one is written to `%AppData%\mydock\config.json`; the notch reloads on `Local\MyDockConfigChanged`.
Design rule: every feature that can annoy someone gets an on/off switch, and the defaults stay quiet.

## General
- Start with Windows
- Monitor, horizontal offset
- Theme (matte / album tint), UI sounds
- Tray icon always present, Quit, Hide for now (1 h / until restart)

## Opening and hover (see TODO "Deferred")
- Expand on hover (on/off), hover delay (100..500 ms)
- Pill grows 4-5 px when the cursor approaches (on/off)
- Browser click-through (on/off) + browser list; the top-edge strip opens the notch
- Click on a notification preview: open the app / open the list / do nothing

## Navigation
- Swipe sensitivity (touchpad distance for one step), the hold of the split and the shelf (magnet strength)
- Mouse wheel navigation (on/off); side buttons (on/off)
- Keyboard: Ctrl+Alt+Left/Right through the deck
- Slide order and which slides are enabled (drag to reorder); launcher moves inside the Control Centre

## Notifications
- Idle preview on/off, preview length (default 3 s), chip in the open notch on/off, chip length
- Glow / badge on/off, badge colour
- Per-app mute list, Do Not Disturb timers (30 min / 1 h / until tomorrow), game and fullscreen rules
- Real Windows notifications (needs package identity), battery banners

## File shelf
- Auto-remove a file after N drag-outs (0 = never)
- Zip default name, temp folder clean-up
- Select mode default, tile size

## Clipboard
- Record clipboard on/off, **pause** (runtime button in the notch, resets on restart)
- Number of items (20), pinned limit (10), image cap (100 MB), record images on/off
- Excluded apps list (`clipExcludeExes`), password-manager marker is always honoured
- Hotkey to open the clipboard (`clipboardHotkey`, default Ctrl+Alt+V)
- Click to paste (on/off), keep the notch open after pasting
- Clear on exit (on/off)

## Media and audio (phase 3)
- Lyrics on the minimized pill, album tint, equalizer on/off
- Mic mute hotkey, live mic dot, output switcher, volume

## Launcher and clock (phase 4)
- Launcher hotkey (Alt+Space), search sources
- Timer on the minimized pill, pomodoro lengths
