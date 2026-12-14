# Authenticode-signs files with signtool.
#
# Certificate (pick one; set as environment variables, never commit them):
#   CHOIRSIX_SIGN_PFX + CHOIRSIX_SIGN_PFX_PASSWORD   a .pfx file and its password
#   CHOIRSIX_SIGN_THUMBPRINT                       a certificate in the current user's store
# Without either, it does nothing and says so (development builds stay unsigned).
#
# A self-signed certificate produces a valid signature that no other machine
# trusts: Windows SmartScreen will still warn. Public releases need a certificate
# from a trusted CA or Azure Trusted Signing (see RELEASE.md).
#
# Usage: pwsh scripts/sign-windows.ps1 -Files a.dll,b.exe [-NoTimestamp]
param(
    [Parameter(Mandatory)] [string[]]$Files,
    [switch]$NoTimestamp,                       # tests only: skip the network call to the timestamp server
    [string]$TimestampUrl = "http://timestamp.digicert.com"
)
$ErrorActionPreference = "Stop"

$certArgs = @()
if ($env:CHOIRSIX_SIGN_PFX) {
    if (-not (Test-Path $env:CHOIRSIX_SIGN_PFX)) { throw "CHOIRSIX_SIGN_PFX not found: $env:CHOIRSIX_SIGN_PFX" }
    $certArgs = @("/f", $env:CHOIRSIX_SIGN_PFX)
    if ($env:CHOIRSIX_SIGN_PFX_PASSWORD) { $certArgs += @("/p", $env:CHOIRSIX_SIGN_PFX_PASSWORD) }
}
elseif ($env:CHOIRSIX_SIGN_THUMBPRINT) {
    $certArgs = @("/sha1", $env:CHOIRSIX_SIGN_THUMBPRINT, "/s", "My")
}
else {
    Write-Warning "No signing certificate configured (CHOIRSIX_SIGN_PFX or CHOIRSIX_SIGN_THUMBPRINT): files left unsigned."
    return
}

$signtool = Get-Command signtool -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
if (-not $signtool) {
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
        Where-Object FullName -match '\\x64\\' | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $signtool) { throw "signtool.exe not found (install the Windows SDK)" }

foreach ($file in $Files) {
    if (-not (Test-Path $file)) { throw "Not found: $file" }
    $signArgs = @("sign", "/fd", "SHA256") + $certArgs
    if (-not $NoTimestamp) { $signArgs += @("/tr", $TimestampUrl, "/td", "SHA256") }
    $signArgs += $file

    & $signtool @signArgs
    if ($LASTEXITCODE -ne 0) { throw "signtool failed for $file (exit code $LASTEXITCODE)" }

    $sig = Get-AuthenticodeSignature $file
    if (-not $sig.SignerCertificate) { throw "No signature found on $file after signing" }
    Write-Host "Signed: $file  ($($sig.SignerCertificate.Subject), status: $($sig.Status))"
}
