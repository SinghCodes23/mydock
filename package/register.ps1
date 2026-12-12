# Gives mydock.exe a package identity so it can read other apps' notifications (optional feature). Run from this folder.
# The FIRST run needs an administrator PowerShell: Windows checks the machine certificate store.
#   powershell -ExecutionPolicy Bypass -File .\register.ps1
# Undo:  powershell -ExecutionPolicy Bypass -File .\register.ps1 -Remove
param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$pkgName = 'mydock.Notch'

if ($Remove) {
    Get-AppxPackage $pkgName | Remove-AppxPackage
    Get-ChildItem Cert:\CurrentUser\My, Cert:\CurrentUser\TrustedPeople | Where-Object Subject -eq 'CN=mydock-dev' | Remove-Item
    try { Get-ChildItem Cert:\LocalMachine\TrustedPeople | Where-Object Subject -eq 'CN=mydock-dev' | Remove-Item } catch { Write-Warning 'Run from an administrator PowerShell to also remove the machine certificate.' }
    Write-Host 'Removed.'
    return
}

if (-not (Test-Path "$here\mydock.exe")) { throw 'mydock.exe must be in the same folder as this script.' }

# Windows SDK tools
$bin = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Directory -ErrorAction SilentlyContinue |
    Where-Object Name -Match '^10\.' | Sort-Object Name -Descending |
    ForEach-Object { Join-Path $_.FullName 'x64' } | Where-Object { Test-Path "$_\makeappx.exe" } | Select-Object -First 1
if (-not $bin) { throw 'Windows SDK not found (needs makeappx.exe and signtool.exe). Install the "Windows SDK" from the Visual Studio installer.' }

# Self-signed code-signing certificate (once), trusted for this user only
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq 'CN=mydock-dev' | Select-Object -First 1
if (-not $cert) {
    $cert = New-SelfSignedCertificate -Type Custom -Subject 'CN=mydock-dev' -KeyUsage DigitalSignature -FriendlyName 'mydock dev' `
        -CertStoreLocation 'Cert:\CurrentUser\My' -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
}
$cer = Join-Path $env:TEMP 'mydock-dev.cer'
Export-Certificate -Cert $cert -FilePath $cer | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation 'Cert:\CurrentUser\TrustedPeople' | Out-Null
try { Import-Certificate -FilePath $cer -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null }
catch { Write-Warning 'Could not trust the certificate machine-wide. Re-run this script once from an administrator PowerShell.' }

# Stage, pack, sign
$stage = Join-Path $env:TEMP 'mydock-pkg-stage'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory $stage | Out-Null
Copy-Item "$here\AppxManifest.xml" $stage
$msix = Join-Path $env:TEMP 'mydock-pkg.msix'
Remove-Item $msix -ErrorAction SilentlyContinue
& "$bin\makeappx.exe" pack /o /d $stage /nv /p $msix | Out-Host
& "$bin\signtool.exe" sign /fd SHA256 /sha1 $cert.Thumbprint /s My $msix | Out-Host

# Register (replacing an older one)
Get-AppxPackage $pkgName | Remove-AppxPackage -ErrorAction SilentlyContinue
Add-AppxPackage -Path $msix -ExternalLocation $here
Write-Host ''
Write-Host 'Registered. Now start mydock.exe from this folder (not by double-clicking an old copy).'
Write-Host 'Windows asks once to allow notification access.'
