# Builds the Windows release: Release build -> tests -> pluginval -> sign the
# binaries -> Inno Setup installer -> sign the installer.
#
# Needs Inno Setup 6 (ISCC.exe). Signing is optional (see sign-windows.ps1).
# Usage: pwsh scripts/build-installer.ps1 [-SkipChecks]
param(
    [switch]$SkipChecks # skip ctest + pluginval (e.g. when CI already ran them)
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    # Version and label come from CMake, so there is one source of truth.
    $cmake = Get-Content CMakeLists.txt -Raw
    $version = [regex]::Match($cmake, 'project\(ChoirSix VERSION ([0-9.]+)').Groups[1].Value
    $label = [regex]::Match($cmake, 'set\(CHOIRSIX_RELEASE_LABEL "([^"]*)"').Groups[1].Value
    if (-not $version) { throw "Could not read the version from CMakeLists.txt" }
    Write-Host "== ChoirSix $version$(if ($label) { "-$label" })"

    cmake --preset vs2022
    if ($LASTEXITCODE -ne 0) { throw "configure failed" }
    cmake --build --preset vs2022-release --parallel
    if ($LASTEXITCODE -ne 0) { throw "build failed" }

    if (-not $SkipChecks) {
        ctest --preset vs2022-release
        if ($LASTEXITCODE -ne 0) { throw "tests failed" }
        pwsh -NoProfile -File scripts/pluginval.ps1 -Config Release -Strictness 10
        if ($LASTEXITCODE -ne 0) { throw "pluginval failed" }
    }

    $artefacts = Join-Path $root "build/vs2022/ChoirSix_artefacts/Release"
    $binaries = @(
        (Join-Path $artefacts "VST3/ChoirSix.vst3/Contents/x86_64-win/ChoirSix.vst3"),
        (Join-Path $artefacts "Standalone/ChoirSix.exe")
    )
    pwsh -NoProfile -File scripts/sign-windows.ps1 -Files $binaries
    if ($LASTEXITCODE -ne 0) { throw "signing failed" }

    $iscc = @(
        (Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
    if (-not $iscc) { throw "Inno Setup 6 not found (https://jrsoftware.org/isinfo.php, or: winget install JRSoftware.InnoSetup)" }

    $out = Join-Path $root "build/installer"
    New-Item -ItemType Directory -Force $out | Out-Null
    & $iscc "/DAppVersion=$version" "/DReleaseLabel=$label" "/DArtefacts=$artefacts" "/DOutputDir=$out" "installer/windows/ChoirSix.iss"
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }

    $installer = Get-ChildItem $out -Filter "ChoirSix-*-Windows-x64.exe" | Sort-Object LastWriteTime | Select-Object -Last 1
    pwsh -NoProfile -File scripts/sign-windows.ps1 -Files $installer.FullName
    if ($LASTEXITCODE -ne 0) { throw "signing the installer failed" }

    Write-Host "== Installer: $($installer.FullName)"
}
finally {
    Pop-Location
}
