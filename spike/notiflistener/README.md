# Notification listener spike

Question: can mydock read the toasts other apps post, with a sparse-package identity and no store packaging?

1. Get `notiflistener.exe` (the CI artifact `notiflistener-windows-x64`, or build target `notiflistener`).
2. Put `notiflistener.exe` and the other files from this folder in one folder.
3. `powershell -ExecutionPolicy Bypass -File .\register.ps1` (needs the Windows SDK for makeappx / signtool).
4. Run `.\notiflistener.exe`. First line must show `[identity] mydock.NotifSpike_...`; then `[access] Allowed`.
5. Trigger notifications (Phone Link, HP apps, a chat app, a calendar reminder) and send me the printed lines.
6. Test again with Windows banners switched off (Settings > System > Notifications) to see if they are still delivered.
7. `register.ps1 -Remove` undoes everything.

What I need back: the three first lines, a few `[toast]` lines, and whether `[event] NotificationChanged` registered.
