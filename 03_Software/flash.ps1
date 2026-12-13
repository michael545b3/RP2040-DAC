# Copies 02_Firmware\build\<Target>.uf2 to the RP2040 in BOOTSEL mode (drive "RPI-RP2").
# If the DAC firmware is running, it is put into BOOTSEL mode automatically
# (bootsel.ps1, no button needed). Otherwise: hold BOOTSEL while plugging in USB.
# Usage:  flash.ps1                         -> rp2040_dac (Pico + module)
#         flash.ps1 -Target rp2040_dac_reva -> own PCB RevA
param([string]$Target = 'rp2040_dac')
$ErrorActionPreference = 'Stop'
$uf2 = Join-Path $PSScriptRoot "..\02_Firmware\build\$Target.uf2"
if (-not (Test-Path $uf2)) { Write-Host "No UF2 found - build first (02_Firmware\build.ps1)."; exit 1 }

function Find-Rp2Drive {
    Get-Volume -ErrorAction SilentlyContinue | Where-Object { $_.FileSystemLabel -eq 'RPI-RP2' -and $_.DriveLetter } | Select-Object -First 1
}

if (-not (Find-Rp2Drive)) {
    & (Join-Path $PSScriptRoot 'bootsel.ps1')
    if ($LASTEXITCODE -ne 0) { Write-Host "-> Hold BOOTSEL while plugging in USB." }
}

Write-Host "Waiting for drive RPI-RP2 ..."
for ($i = 0; $i -lt 60; $i++) {
    $vol = Find-Rp2Drive
    if ($vol) {
        $dest = "$($vol.DriveLetter):\"
        Copy-Item $uf2 $dest
        Write-Host "Flashed to $dest - the DAC is rebooting now."
        exit 0
    }
    Start-Sleep -Seconds 1
}
Write-Host "No RPI-RP2 drive found (waited 60 s)."
exit 1
