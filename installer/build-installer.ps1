# Builds mydock (Release), signs it, packs the installer and signs that too.
#   powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1 -PfxPath "C:\path\to\your.pfx"
# The password is asked for (hidden) or read from the MYDOCK_PFX_PASSWORD environment variable.
# Without -PfxPath the result is simply unsigned. The .pfx is only read from where it already is: it is never copied,
# written into the repo, or put in the installer. Run it from an "x64 Native Tools" / x64 Developer PowerShell.
param(
    [string]$PfxPath = '',
    [switch]$UseStoreCert,   # sign with the 'mydock-dev' certificate already in your Windows certificate store (no file, no password)
    [string]$TimestampUrl = 'http://timestamp.digicert.com'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

# --- build
cmake --preset x64-Release
cmake --build --preset x64-Release
$bin = Join-Path $root 'out\build\x64-Release'
foreach ($f in 'mydock.exe', 'mydock_control.exe') { if (-not (Test-Path (Join-Path $bin $f))) { throw "$f was not built." } }

# --- signing helpers
$signtool = $null
$signArgs = @()
$signCert = $null
if ($PfxPath -or $UseStoreCert) {
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '\\x64\\' } | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
    if (-not $signtool) { throw 'signtool.exe not found (install the Windows SDK).' }
    if ($UseStoreCert) {
        $signCert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq 'CN=mydock-dev' | Select-Object -First 1
        if (-not $signCert) { throw "No 'mydock-dev' certificate in your Windows certificate store." }
        $signArgs = @('/sha1', $signCert.Thumbprint, '/s', 'My')
    } else {
        if (-not (Test-Path $PfxPath)) { throw "No such file: $PfxPath" }
        $pw = $env:MYDOCK_PFX_PASSWORD
        if (-not $pw) {
            $sec = Read-Host 'Password for the .pfx' -AsSecureString
            $pw = [Runtime.InteropServices.Marshal]::PtrToStringBSTR([Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
        }
        $signCert = New-Object Security.Cryptography.X509Certificates.X509Certificate2 $PfxPath, $pw
        $signArgs = @('/f', $PfxPath, '/p', $pw)
    }
}
function Sign([string[]]$files) {
    if (-not $signtool) { return }
    & $signtool sign @signArgs /fd SHA256 /tr $TimestampUrl /td SHA256 /d 'mydock' @files
    if ($LASTEXITCODE -ne 0) { throw 'Signing failed.' }
}

Sign @((Join-Path $bin 'mydock.exe'), (Join-Path $bin 'mydock_control.exe'))

# --- notification package (signed with YOUR certificate so users need no Windows SDK): mydock.msix + mydock.cer (public part only)
$stageDir = Join-Path $PSScriptRoot 'staging'
Remove-Item $stageDir -Recurse -Force -ErrorAction SilentlyContinue
$withNotif = $false
if ($signtool) {
    $makeappx = Join-Path (Split-Path $signtool) 'makeappx.exe'
    if (Test-Path $makeappx) {
        New-Item -ItemType Directory $stageDir | Out-Null
        $cert = $signCert
        $pkg = Join-Path $stageDir 'pkg'
        New-Item -ItemType Directory $pkg | Out-Null
        $manifest = Get-Content (Join-Path $root 'package\AppxManifest.xml') -Raw
        $subject = [Security.SecurityElement]::Escape($cert.Subject)
        $manifest = $manifest -replace 'Publisher="[^"]*"', ('Publisher="' + $subject + '"')
        Set-Content (Join-Path $pkg 'AppxManifest.xml') $manifest -Encoding UTF8
        Copy-Item (Join-Path $root 'package\Assets') (Join-Path $pkg 'Assets') -Recurse
        & $makeappx pack /o /d $pkg /nv /p (Join-Path $stageDir 'mydock.msix') | Out-Host
        if ($LASTEXITCODE -ne 0) { throw 'makeappx failed.' }
        & $signtool sign @signArgs /fd SHA256 /tr $TimestampUrl /td SHA256 (Join-Path $stageDir 'mydock.msix')
        if ($LASTEXITCODE -ne 0) { throw 'Signing the package failed.' }
        [IO.File]::WriteAllBytes((Join-Path $stageDir 'mydock.cer'), $cert.Export('Cert'))  # public certificate only, never the key
        Remove-Item $pkg -Recurse -Force
        $withNotif = $true
    }
}

# --- pack
$iscc = @("${env:ProgramFiles(x86)}", $env:ProgramFiles, "$env:LOCALAPPDATA\Programs") |
    ForEach-Object { Get-ChildItem $_ -Directory -Filter 'Inno Setup*' -ErrorAction SilentlyContinue } |
    Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'ISCC.exe' } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup not found. Install it from https://jrsoftware.org/isdl.php' }
$isccArgs = @("/DBuildDir=$bin")
if ($withNotif) { $isccArgs += "/DWithNotif=1" }
& $iscc @isccArgs (Join-Path $PSScriptRoot 'mydock.iss')
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup failed.' }

$setup = Get-ChildItem (Join-Path $PSScriptRoot 'output') -Filter 'mydock-setup-*.exe' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
Sign @($setup.FullName)
Write-Host ''
Remove-Item $stageDir -Recurse -Force -ErrorAction SilentlyContinue
Write-Host "Done: $($setup.FullName)"
if (-not $withNotif) { Write-Host 'Note: the notification-reading option is only included in signed builds.' }
if (-not $signtool) { Write-Host 'Note: unsigned (no certificate given).' }
