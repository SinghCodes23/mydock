; mydock installer (Inno Setup 6). Build it with installer\build-installer.ps1 (it builds, signs and packs).
; Installs for the current user only: no administrator prompt, nothing outside your own profile.
#define AppName "mydock"
#define AppVersion "1.0.0"
#ifndef BuildDir
  #define BuildDir "..\out\build\x64-Release"
#endif

[Setup]
AppId={{8F3C2A7E-5B1D-4E6A-9C42-6D0A1B7E3F10}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=mydock
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
OutputDir=output
OutputBaseFilename=mydock-setup-{#AppVersion}
SetupIconFile=..\assets\mydock.ico
UninstallDisplayIcon={app}\mydock.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no

[Tasks]
Name: "startup"; Description: "Start mydock when I sign in to Windows"
#ifdef WithNotif
Name: "notifications"; Description: "Show other apps' notifications in the notch (Windows asks for permission once)"
#endif
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#BuildDir}\mydock.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\mydock_control.exe"; DestDir: "{app}"; Flags: ignoreversion
; files for the optional "read other apps' notifications" setup (tray: "Set up notification reading")
Source: "..\package\AppxManifest.xml"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\package\register.ps1"; DestDir: "{app}"; Flags: ignoreversion
#ifdef WithNotif
Source: "staging\mydock.msix"; DestDir: "{app}"; Flags: ignoreversion
Source: "staging\mydock.cer"; DestDir: "{app}"; Flags: ignoreversion
Source: "enable-notifications.ps1"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "..\package\Assets\*"; DestDir: "{app}\Assets"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\mydock"; Filename: "{app}\mydock.exe"
Name: "{autoprograms}\mydock settings"; Filename: "{app}\mydock_control.exe"
Name: "{autodesktop}\mydock"; Filename: "{app}\mydock.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "mydock"; ValueData: """{app}\mydock.exe"""; Flags: uninsdeletevalue; Tasks: startup

[Run]
#ifdef WithNotif
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File ""{app}\enable-notifications.ps1"""; Verb: runas; Flags: shellexec runhidden waituntilterminated; Tasks: notifications; StatusMsg: "Allowing notification access..."
#endif
Filename: "{app}\mydock.exe"; Description: "Start mydock now"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File ""{app}\enable-notifications.ps1"" -Remove"; Flags: runhidden skipifdoesntexist; RunOnceId: "RemoveNotifPackage"
Filename: "{sys}\taskkill.exe"; Parameters: "/f /im mydock.exe"; Flags: runhidden; RunOnceId: "KillNotch"
Filename: "{sys}\taskkill.exe"; Parameters: "/f /im mydock_control.exe"; Flags: runhidden; RunOnceId: "KillSettings"

[UninstallDelete]
; mydock keeps only its settings; removing the app removes them too
Type: filesandordirs; Name: "{userappdata}\mydock"
Type: filesandordirs; Name: "{localappdata}\mydock"
