# Who owns the notch (priority ladder)

Highest first. Everything below yields to everything above it; nothing is ever lost, it just waits.

1. **Launcher** (Alt+Space)
2. **Expanded view** (slides)
3. **Finished-timer alert**
4. **Fullscreen mini pill** (video/game fullscreen: only a tiny bell)
5. **Toast** (feedback for your own action: copied, battery, volume)
6. **Notification card** (banner preview)
7. **Now-playing pill**
8. **Clock**

Rules that follow from it:
- A notification arriving while 1-5 owns the notch is counted on the bell and waits in the list (no banner later, no flicker).
- Do Not Disturb and Focus blocks silence the notification card, never the toast or the timer alert.
- The now-playing text and the clock fade out while a card or toast is up and return after.
- Right-click the notch -> **Show FPS** prints `owner: <name>` so a bug report can say who was in charge.
