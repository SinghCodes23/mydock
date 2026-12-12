@echo off
rem Double-click me: builds mydock, signs it with your .pfx (optional) and makes installer\output\mydock-setup-1.0.0.exe
setlocal
cd /d "%~dp0\.."

rem find Visual Studio's x64 build environment
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" ( echo Visual Studio is not installed. & pause & exit /b 1 )
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR ( echo Visual Studio C++ tools were not found. & pause & exit /b 1 )
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul

rem let the user pick the .pfx (Cancel = build unsigned)
set "PFX="
for /f "usebackq delims=" %%f in (`powershell -NoProfile -Command "Add-Type -AssemblyName System.Windows.Forms; $d=New-Object System.Windows.Forms.OpenFileDialog; $d.Title='Pick your signing certificate (.pfx) - Cancel to use the mydock-dev certificate or build unsigned'; $d.Filter='Certificate (*.pfx)|*.pfx'; if($d.ShowDialog() -eq 'OK'){$d.FileName}"`) do set "PFX=%%f"

set "USESTORE="
if not defined PFX (
  for /f "usebackq delims=" %%f in (`powershell -NoProfile -Command "if(Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq 'CN=mydock-dev'){ Add-Type -AssemblyName System.Windows.Forms; if([Windows.Forms.MessageBox]::Show('No .pfx picked. Sign with the mydock-dev certificate already on this PC?','mydock installer','YesNo') -eq 'Yes'){'yes'} }"`) do set "USESTORE=%%f"
)

if defined PFX (
  powershell -NoProfile -ExecutionPolicy Bypass -File "installer\build-installer.ps1" -PfxPath "%PFX%"
) else if defined USESTORE (
  powershell -NoProfile -ExecutionPolicy Bypass -File "installer\build-installer.ps1" -UseStoreCert
) else (
  powershell -NoProfile -ExecutionPolicy Bypass -File "installer\build-installer.ps1"
)
echo.
pause
