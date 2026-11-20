# Motion numbers (from the Motion Lab)

Spring: x'' = k*(target-x) - c*v, 240 Hz substeps.

| Item | k | c | damping ratio |
|---|---|---|---|
| expand | 510 | 55 | 1.22 (no bounce) |
| collapse | 520 | 46 | 1.01 |
| slide | 370 | 38 | 0.99 |
| tile landing | 200 | 16 | 0.57 (bouncy) |

contentDelayMs = 90, ripple = 250 ms at strength 0.1, bell swing = 22 deg, 3 swings/s, decay 3.8.
Applied in Phase 2.2a (the bell numbers are already used by the notification visuals).

## Notification light
Corner glow: arrival pulse (rises in 0.4 s, settles over ~2 s), steady 0.14 + 0.07 per extra unread (0.14, 0.21, 0.28, 0.35, 0.42, cap 0.45); pulse = steady + 0.22; radius grows 8% per extra unread (up to +32%).
Do Not Disturb: no corner glow, bell swings at 40 %, small orange ball (r 2.8) with a 9 px glow.
