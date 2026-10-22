# Builds the e-load firmware for the PC (with the fake HAL in this folder) and
# runs a test script against it. No Nucleo or PCB needed.
#
#   powershell -ExecutionPolicy Bypass -File tools\host_sim\run_tests.ps1
#   powershell -ExecutionPolicy Bypass -File tools\host_sim\run_tests.ps1 -Script tests\faults.txt
#
# Needs a 32-bit MinGW gcc (C:\MinGW\bin\gcc.exe on this PC). Screenshots of
# the display are written to tools\host_sim\out\shots as .pgm, and converted
# to .png by pgm_to_png.py if Python is installed.
param(
    [string]$Script = "tests\all.txt",
    [string]$Gcc = "C:\MinGW\bin\gcc.exe"
)

$ErrorActionPreference = "Stop"
# gcc's compiler stages need MinGW's own DLLs, which live next to gcc.exe
$env:PATH = (Split-Path $Gcc) + ";" + $env:PATH
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here "..\..")).Path
$out = Join-Path $here "out"
$inc = Join-Path $out "inc"
$shots = Join-Path $out "shots"
New-Item -ItemType Directory -Force $inc, $shots | Out-Null

# Firmware headers, minus CubeMX's main.h and the STM32 HAL ones, so that the
# PC stand-in shim\main.h is the one every file includes
Get-ChildItem (Join-Path $root "Core\Inc\*.h") |
    Where-Object { $_.Name -ne "main.h" -and $_.Name -notlike "stm32*" } |
    Copy-Item -Destination $inc -Force

$modules = "app", "board", "console", "control", "datalog", "measure", "screens",
           "sequencer", "settings", "sim_load", "ui", "sharp_lcd"
$src = $modules | ForEach-Object { Join-Path $root "Core\Src\$_.c" }
$src += (Join-Path $here "host_hal.c"), (Join-Path $here "host_ano.c"), (Join-Path $here "host_main.c")
$exe = Join-Path $out "host_sim.exe"

Write-Host "Building $exe"
& $Gcc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter "-I$here\shim" "-I$inc" "-I$here" @src -o $exe -lm
if ($LASTEXITCODE -ne 0) { throw "build failed" }

$scriptPath = Join-Path $here $Script
Write-Host "Running $scriptPath"
& $exe $scriptPath $shots
$result = $LASTEXITCODE

$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) { & python (Join-Path $here "pgm_to_png.py") $shots | Out-Null }

exit $result
