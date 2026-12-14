# Copies the built VST3 into the system VST3 folder, where Ableton Live (and
# other hosts) look for plugins. Asks for administrator rights (UAC) if needed.
# Usage: pwsh scripts/install-vst3.ps1 [-Config Release]
param(
    [string]$Config = "Release"
)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$source = Join-Path $root "build/vs2022/ChoirSix_artefacts/$Config/VST3/ChoirSix.vst3"
$targetDir = Join-Path $env:CommonProgramFiles "VST3"
$target = Join-Path $targetDir "ChoirSix.vst3"

if (-not (Test-Path $source)) {
    throw "Build not found: $source`nBuild it first: cmake --build --preset vs2022-release"
}

# Hosts keep the plugin's DLL loaded, so it can't be replaced while they run.
$hosts = Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -like "Ableton Live*" -or $_.ProcessName -in @("reaper", "Cubase*", "Bitwig Studio") }
if ($hosts) {
    throw "Close these first (they may have the plugin loaded): $(($hosts.ProcessName | Sort-Object -Unique) -join ', ')"
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    Write-Host "Administrator rights are needed to write to $targetDir - Windows will ask for permission."
    $copy = "New-Item -ItemType Directory -Force -Path '$targetDir' | Out-Null; " +
            "if (Test-Path '$target') { Remove-Item -Recurse -Force '$target' }; " +
            "Copy-Item -Recurse -Force '$source' '$target'"
    $p = Start-Process -FilePath "powershell.exe" -ArgumentList "-NoProfile", "-Command", $copy -Verb RunAs -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "Copy failed (exit code $($p.ExitCode))" }
}
else {
    New-Item -ItemType Directory -Force -Path $targetDir | Out-Null
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    Copy-Item -Recurse -Force $source $target
}

if (-not (Test-Path (Join-Path $target "Contents/x86_64-win/ChoirSix.vst3"))) {
    throw "Copy finished but the plugin binary is missing in $target"
}
Write-Host "Installed: $target"
Write-Host "In Live: Preferences > Plug-ins > 'Use VST3 Plug-in System Folders' On, then Rescan."
