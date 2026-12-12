# Package identity for mydock (optional)

Only needed for the notification feature (mydock reads other apps' notifications and shows them in the notch).
Without it mydock works exactly as before; the feature just stays off.

1. Put `AppxManifest.xml` and `register.ps1` next to `mydock.exe` (the CI artifact has them).
2. Open PowerShell **as administrator** once and run `powershell -ExecutionPolicy Bypass -File .\register.ps1`
   (the admin part only trusts the self-signed certificate).
3. Start `mydock.exe` from that folder. Windows asks once to allow notification access.
4. Undo: `register.ps1 -Remove`.

Per-app rules live in `%AppData%\mydock\config.json`: `"notifRules": ["whatsapp=bell", "omen gaming hub=mute"]`
(lowercase app name; `bell` = counted in the list but no banner, `mute` = dropped). `"notifListen": false` turns the feature off.
