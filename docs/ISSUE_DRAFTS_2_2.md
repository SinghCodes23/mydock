# Issue drafts for Phase 2.2 / 2.2a / 2.3
Milestones to create: `Phase 2.2a`, `Phase 2.2`, `Phase 2.3`. Labels: add `ui`, `animation`, `idea`.
Backlog items get the `idea` label and no milestone.

## Milestone Phase 2.2a - animation engine
1. **Display-synced frame clock** - frames only while animating, dt from QPC, no polling when idle.
2. **Pill shape morph** - width, height and corner radius animate together; content fades in after the shape grows.
3. **Spring tuning** - bouncy expand, quick no-bounce collapse; reduce-motion respected.
4. **Black + glass look** - pure black pill, translucent panels, 1 px edge, accent colour per slide.
5. **Drop box effects** - ripple on drop, tile landing bounce, empty-drag state (marching border, cursor glow, "Drop N files").
6. **Motion lab preview** - HTML page with sliders to agree the spring numbers first.

## Milestone Phase 2.2 - Clipboard + Shelf slide
1. **Slide reorder + launcher button** - Media, Control, Clock, Clipboard; magnifier top-left of Control Centre.
2. **Clipboard slide with images** - 20 items, full-pixel PNG on disk, thumbnails in RAM, pin, exclude-apps, pause.
3. **Click-to-paste + Ctrl+Alt+V**.
4. **Split view** - clipboard left, shelf right, fading previews, shown only when files are staged.
5. **Swipe / wheel navigation** - clipboard-full <-> split <-> shelf-full, animated; wheel scrolls content first.
6. **Snip header** - scissors button + hotkey, snip lands in the clipboard as an image, "to shelf" action.
7. **Icon set** - nav icons (issue #4), scissors, zipper file, tray, magnifier, bell, copy, clear.
8. **Right-click menus** - shelf file and clipboard item.

## Milestone Phase 2.3 - pill states
1. **Idle time** - HH:MM in the notch shape, minute-aligned one-shot timer, digit roll.
2. **Fullscreen mini pill** - shows nothing, swinging bell on notification.
3. **Presentation hide + hide-for-now hotkey**.
4. **Hide for now / DND** - durations, moon icon.
5. **Pill right-click menu + tray icon (always)**.
6. **Banner queue + copy toast**.
7. **Battery banners**.
