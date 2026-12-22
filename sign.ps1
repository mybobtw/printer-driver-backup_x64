# Authenticode-sign the built exe. No network access needed.
# Certificate source (first match wins):
#   SIGN_PFX (+ SIGN_PFX_PASSWORD)  - a .pfx file
#   SIGN_THUMBPRINT                 - a cert already in CurrentUser\My or LocalMachine\My
#   otherwise                       - a self-signed code-signing cert kept in CurrentUser\My
# Optional: SIGN_TIMESTAMP_URL (needs network; skipped when not set).
param([Parameter(Mandatory = $true)][string]$Path)
$ErrorActionPreference = 'Stop'
# a parent PowerShell 7 session can leak its module path and break the Cert: drive; use the built-in modules only
$env:PSModulePath = Join-Path $PSHOME 'Modules'
$cert = $null
if ($env:SIGN_PFX) {
    $cert = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($env:SIGN_PFX, $env:SIGN_PFX_PASSWORD)
    Write-Host "Using PFX: $env:SIGN_PFX"
}
elseif ($env:SIGN_THUMBPRINT) {
    $cert = Get-ChildItem Cert:\CurrentUser\My, Cert:\LocalMachine\My | Where-Object { $_.Thumbprint -eq $env:SIGN_THUMBPRINT -and $_.HasPrivateKey } | Select-Object -First 1
    if (-not $cert) { throw "Certificate with thumbprint $env:SIGN_THUMBPRINT not found" }
    Write-Host "Using certificate $($cert.Subject)"
}
else {
    $subject = 'CN=PrinterDriverBackup Self-Signed'
    $cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $subject -and $_.NotAfter -gt (Get-Date).AddDays(30) -and $_.HasPrivateKey } | Sort-Object NotAfter -Descending | Select-Object -First 1
    if (-not $cert) {
        $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject -CertStoreLocation Cert:\CurrentUser\My -KeyUsage DigitalSignature -KeyExportPolicy Exportable -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(5)
        Write-Host "Created self-signed certificate $($cert.Thumbprint)"
    }
    else { Write-Host "Using self-signed certificate $($cert.Thumbprint)" }
}
$args2 = @{ FilePath = $Path; Certificate = $cert; HashAlgorithm = 'SHA256' }
if ($env:SIGN_TIMESTAMP_URL) { $args2.TimestampServer = $env:SIGN_TIMESTAMP_URL }
$sig = Set-AuthenticodeSignature @args2
Write-Host "Signature status: $($sig.Status) - $($sig.StatusMessage)"
if (-not $sig.SignerCertificate) { throw 'Signing failed' }
$cer = Join-Path (Split-Path -Parent $Path) 'PrinterDriverBackup.cer'
Export-Certificate -Cert $sig.SignerCertificate -FilePath $cer -Force | Out-Null
Write-Host "Public certificate: $cer"
