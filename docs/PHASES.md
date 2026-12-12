# mydock roadmap

Each phase = one branch = one pull request. Merge only when it builds and passes the test list.

| Phase | Branch | Scope | Status |
|---|---|---|---|
| 1 | `phase-1-notch-core` | CMake, config, notch window, spring physics, context guard (browser click-through, fullscreen video, game dormant, DND), top-edge drop strip | Done, tested |
| 2 | `phase-2-file-dock` | File Dock: hard priority override, tiles + icons, drag-out, zip with rename, auto-clean, screen snip, clipboard ring | Done, tested (3.4 MB idle) |
| 2.1 | `feature/dock-selection`, `feature/multi-drop` | Marquee multi-select, zip selected, dock only with files (merged); 3 drops per file | Done |
| 2.2a | `feature/animation-engine` | Frame clock, pill morph, springs, black/glass look, drop ripple, motion lab | Built: frame clock, Motion Lab springs, content delay. Left: black/glass look polish, flared top corners (optional) |
| 2.2 | `feature/clipboard-slide` (several PRs) | PR 1 (structure): clipboard slide, split view, shelf priority, idle badge. Then fading previews, Select, drag thumbnail, images, pin, click-to-paste, right-click menus | PR 1 + PR 2 + clipboard rebuild built |
| 2.3 | `feature/pill-states` | Idle time, fullscreen mini pill, hide / DND, tray icon, banner queue | Part 1 + part 2 built (clock, tray, hide, DND timers, fullscreen mini bell, PowerPoint hides, copy toast, battery banners); needs a real-build test |
| 3 | `phase-3-media-audio` | MediaLyrics (GSMTC / Spotify, album art 64x64, equalizer, click-to-redirect, LRCLIB lyrics) + AudioControl (mic mute, live mic dot, output switcher, volume) | Not started |
| 4 | `phase-4-launcher-clock` | QuickLauncher (Alt+Space) + ClockNotify (timer, stopwatch, pomodoro, Windows / Phone Link notifications) | Built, awaiting tests (launcher, timer/focus, notification listener) |
| 5 | `phase-5-control-app` | `mydock_control.exe`: slide order and toggles, behavior rules, hotkeys, appearance, live config sync | Not started |

## Definition of done (every phase)

- Builds in Release with no warnings on MSVC (the GitHub check is green).
- The phase's test list passes on a real Windows 11 machine.
- Idle memory measured as **Private Working Set** and written in the PR.
- No polling loops added: everything is event-driven, timers stop when collapsed or dormant.
- README updated.

## Phase 3 detail (next)

- Slide `music`: now-playing from `GlobalSystemMediaTransportControlsSessionManager` (Spotify, browsers, anything that reports media).
- Album art downscaled with WIC to 64x64 on receipt; the old bitmap is released.
- Minimized music state: art left, equalizer bars right from `IAudioMeterInformation`, optional lyric ticker.
- Click the song title to bring the source app to the front.
- Lyrics from lrclib.net through WinHTTP, parsed to `{timestamp_ms, text}`, previous track freed.
- Universal mic mute (default capture endpoint), live mic dot, output switcher, volume / brightness.

## Phase 4 detail

- `Alt+Space` launcher with a cached Start Menu `.lnk` list and Windows Search queries.
- Timer / stopwatch / pomodoro on `steady_clock`, no ticking while collapsed.
- `UserNotificationListener` banners, suppressed in DND and game dormant mode.

## Phase 5 detail

- Separate Win32/Direct2D settings app, 0 MB when closed.
- Writes `%AppData%\mydock\config.json` atomically and signals `Local\MyDockConfigChanged`.
