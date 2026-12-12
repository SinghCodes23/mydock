# Installer

`mydock.iss` is an Inno Setup 6 script: per-user install (no admin prompt), Start Menu shortcuts, an optional
"start with Windows" task (on by default), clean uninstall (also removes `%AppData%\mydock`).

Build: install Inno Setup 6 and the Windows SDK, open an x64 Developer PowerShell in the repo root, then

    powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1 -PfxPath "C:\path\to\your.pfx"

The result is `installer\output\mydock-setup-1.0.0.exe`.

## Keeping the .pfx private
- It is only read from where you keep it. The script never copies it, and it is not in the installer.
- `.gitignore` blocks `*.pfx`, `*.p12`, `*.key` and `installer/output/`.
- For a GitHub release, upload **only** `mydock-setup-*.exe` from `installer\output`.

## Easiest way
Double-click `Build installer.bat` (needs Visual Studio C++ tools, Windows SDK and Inno Setup 6 installed). It asks you to pick your .pfx
in a normal file dialog (Cancel = unsigned) and then the password. People who download the result just double-click it.
