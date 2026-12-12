# Lets mydock read other apps' notifications (optional). Used by the installer and by the tray's "Set up notification reading".
# Runs elevated once (Windows shows its normal permission prompt). Needs no Windows SDK: the package is signed at build time.
param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if ($Remove) {
    Get-AppxPackage 'mydock.Notch' | Remove-AppxPackage -ErrorAction SilentlyContinue
    try {
        $c = New-Object Security.Cryptography.X509Certificates.X509Certificate2 "$here\mydock.cer"
        Get-ChildItem Cert:\LocalMachine\TrustedPeople, Cert:\CurrentUser\TrustedPeople | Where-Object Thumbprint -eq $c.Thumbprint | Remove-Item -ErrorAction SilentlyContinue
    } catch {}
    return
}
Import-Certificate -FilePath "$here\mydock.cer" -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null
Get-AppxPackage 'mydock.Notch' | Remove-AppxPackage -ErrorAction SilentlyContinue
Add-AppxPackage -Path "$here\mydock.msix" -ExternalLocation $here
