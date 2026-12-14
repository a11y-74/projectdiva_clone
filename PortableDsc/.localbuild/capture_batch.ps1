# Batch diagnostic capture for the reported PVs.
# Renders one screenshot per (pv, time) with full trace logs enabled.
param(
    [string]$Exe = 'diva-3d-pv-base.exe',
    [string]$Tag = 'base'
)

$ErrorActionPreference = 'Continue'
$here = Split-Path $PSScriptRoot -Parent          # ...\PortableDsc
$outDir = Join-Path $here 'build-pc'
Set-Location $outDir

$env:PV_TRACE = '1'
$env:PV_TRACE_SCENE = '1'
$env:PV_TRACE_TEXTURES = '1'

# pv id -> times (seconds)
$plan = @(
    @{ pv = 629; times = @(40, 62, 90) },   # Negaposi*Continues  - toon, rainbow bg
    @{ pv = 641; times = @(20, 60) },       # Rin-chan Now!       - everything dark
    @{ pv = 642; times = @(30, 60) },       # Sweet Devil         - robot hands anim
    @{ pv = 213; times = @(30) },           # Luka Luka Night Fever - mini Luka
    @{ pv = 268; times = @(30) },           # Catch the Wave      - black bg
    @{ pv = 266; times = @(30, 60) },       # Ghost Rule          - rainbow instead of flashes
    @{ pv = 257; times = @(30) },           # shake it!           - scene problem
    @{ pv = 628; times = @(30, 60) },       # FREELY TOMORROW     - hair bugs
    @{ pv = 248; times = @(60, 75) },       # Arifureta           - too much fog in chorus
    @{ pv = 723; times = @(30, 60) },       # 2D Dream Fever      - textures / 2d env
    @{ pv = 724; times = @(30, 60) },       # Envy Cat Walk       - shaders / 2d elements
    @{ pv = 729; times = @(30, 60) }        # Mind Committee      - locations
)

foreach ($item in $plan) {
    foreach ($t in $item.times) {
        $name = "$Tag$($item.pv)-$t"
        $png = Join-Path $outDir "$name.png"
        $log = Join-Path $outDir "$name.log"
        if (Test-Path $png) { Write-Host "skip $name"; continue }
        Write-Host "== $name =="
        & (Join-Path $outDir $Exe) --pv $item.pv --time $t --no-audio --screenshot $png *> $log
        Write-Host "   exit=$LASTEXITCODE size=$(if (Test-Path $png) {(Get-Item $png).Length} else {0})"
    }
}
Write-Host 'BATCH DONE'
