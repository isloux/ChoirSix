# Downloads pluginval (once) and validates the built VST3.
# Usage: pwsh scripts/pluginval.ps1 [-Config Release] [-Strictness 5]
param(
    [string]$Config = "Release",
    [int]$Strictness = 5,
    [string]$Version = "v1.0.4"
)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$toolDir = Join-Path $root "tools/pluginval-$Version"
$exe = Join-Path $toolDir "pluginval.exe"

if (-not (Test-Path $exe)) {
    New-Item -ItemType Directory -Force -Path $toolDir | Out-Null
    $zip = Join-Path $toolDir "pluginval_Windows.zip"
    $url = "https://github.com/Tracktion/pluginval/releases/download/$Version/pluginval_Windows.zip"
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
    Expand-Archive -Path $zip -DestinationPath $toolDir -Force
    Remove-Item $zip
}

$vst3 = Join-Path $root "build/vs2022/ChoirSix_artefacts/$Config/VST3/ChoirSix.vst3"
if (-not (Test-Path $vst3)) { throw "VST3 not found: $vst3 (build the '$Config' configuration first)" }

# pluginval.exe is a GUI-subsystem app: '&' would not wait for it or set
# $LASTEXITCODE, so use Start-Process -Wait and read ExitCode explicitly.
$logDir = Join-Path $root "build/pluginval"
$argList = @("--strictness-level", $Strictness, "--validate-in-process",
             "--output-dir", "`"$logDir`"", "--validate", "`"$vst3`"")
$p = Start-Process -FilePath $exe -ArgumentList $argList -Wait -PassThru -NoNewWindow
if ($p.ExitCode -ne 0) { throw "pluginval failed with exit code $($p.ExitCode) (logs in $logDir)" }
Write-Host "pluginval passed (strictness $Strictness)"
