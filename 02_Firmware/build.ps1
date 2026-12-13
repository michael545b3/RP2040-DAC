# Builds the firmware -> build\rp2040_dac.uf2
# Usage:  powershell -ExecutionPolicy Bypass -File build.ps1 [-Clean]
param([switch]$Clean)

$ErrorActionPreference = 'Stop'
$r = Join-Path $env:USERPROFILE '.pico-sdk'
$env:PATH = "$r\cmake\v4.3.4\bin;$r\ninja\v1.13.2;$r\toolchain\15_2_Rel1\bin;$r\git\cmd;$env:PATH"

Set-Location $PSScriptRoot
if ($Clean -and (Test-Path build)) { Remove-Item -Recurse -Force build }
if (-not (Test-Path build\build.ninja)) {
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
ninja -C build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "`nOK -> $PSScriptRoot\build\rp2040_dac.uf2"
