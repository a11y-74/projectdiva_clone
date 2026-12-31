param([string]$Viewer = "$PSScriptRoot\..\build-pc\diva-3d-pv.exe", [string]$Rom, [switch]$FullRun)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Viewer).Path
$options = @('--no-audio','--capture-fps','60')
if ($Rom) { $options += @('--rom',$Rom) }
$old = $env:PV_VALIDATE_FT, $env:PV_VALIDATE_SKIRT, $env:PV_TRACE_POSE
Push-Location (Split-Path $exe)
try {
    $env:PV_VALIDATE_SKIRT = $env:PV_TRACE_POSE = '1'
    foreach ($t in 25,42,70,105,155) {
        $env:PV_VALIDATE_FT = if ($t -eq 105) { '1' } else { $null }
        $log = & $exe @options --time $t --screenshot "pv082-$t.png" 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'Screenshot .*: OK') -or !($log -match 'Loading PV 082:')) { throw "PV 082 capture failed at $t" }
        if ($log -match 'GL error|compile failed|link failed|\[SKIRT\].*FAIL') { throw "Renderer or skirt failure at $t" }
        $ticks = @($log -match '^\[SKIRT\].*OK').Count
        if ($ticks -lt 30) { throw "Missing physics ticks at $t" }
        if ($t -eq 25 -and (!($log -match 'actor=0 motion=2 slot=2 ') -or !($log -match 'actor=1 motion=2 slot=3 '))) { throw 'Incorrect clip selection' }
        if ($t -eq 105) {
            if (!($log -match 'linked 255/255 variants') -or !($log -match 'linked 80/80 base programs') -or !($log -match 'animStageDraws=[1-9]')) { throw 'FT library or stage missing' }
            foreach ($name in 'cloth_npr1','hair_npr1','skin_default','item_blinn','sss_skin','blinn_per_vert') {
                if (!($log -match "material $name[01]+ active")) { throw "Missing material $name" }
            }
        }
        Write-Output "PV 082 t=$t skirt checks=$ticks"
    }
    if ($FullRun) {
        $env:PV_VALIDATE_FT = '1'
        $log = & $exe @options --full-run --screenshot pv082-end.png 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'Full run 1120[12] frames') -or
            ($log -match 'GL error|failed|FAIL')) { throw 'Continuous PV 082 run failed' }
        $ticks = @($log -match '^\[SKIRT\].*OK').Count
        if ($ticks -lt 11000) { throw 'Incomplete skirt run' }
        Write-Output "Continuous PV 082 skirt checks=$ticks"
    }
} finally {
    $env:PV_VALIDATE_FT, $env:PV_VALIDATE_SKIRT, $env:PV_TRACE_POSE = $old
    Pop-Location
}
