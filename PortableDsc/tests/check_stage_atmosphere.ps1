param([switch]$LightingOnly)
$ErrorActionPreference = 'Stop'
$flags = 'PV_TRACE','PV_TRACE_SCENE','PV_PROBE_FROM_START','PV_DISABLE_RING','PV_DISABLE_FOG','PV_DISABLE_WEATHER','PV_RAW_YCC','PV_RAW_SHADOW','PV_DISABLE_MLAA'
$old = @{}
Push-Location "$PSScriptRoot\..\build-pc"
try {
    foreach ($flag in $flags) {
        $old[$flag] = [Environment]::GetEnvironmentVariable($flag)
        Remove-Item -LiteralPath "Env:$flag" -ErrorAction SilentlyContinue
    }
    $env:PV_TRACE = '1'
    $env:PV_TRACE_SCENE = '1'
    $cases = @(
        @{ pv=1; time=30; state='height=1.0000 map=1'; flag='PV_DISABLE_RING' }
        @{ pv=611; time=35; state='depth=0.1500'; flag='PV_DISABLE_FOG' }
        @{ pv=7; time=90; state='snow=6144'; flag='PV_DISABLE_WEATHER' }
        @{ pv=83; time=99; state='rain=8192'; flag='PV_DISABLE_WEATHER' }
        @{ pv=82; time=105; state='depth=0.0000 height=0.0000 map=0'; flag='PV_DISABLE_FOG'; clear=$true }
    )
    if ($LightingOnly) { $cases = @() }
    $cases += @(
        @{ pv=32; time=2; state='depth=0.4000'; flag='PV_DISABLE_FOG' }
        @{ pv=724; time=54; state='depth=0.6000'; flag='PV_DISABLE_FOG' }
        @{ pv=248; time=41; state='depth=0.0000'; flag='PV_RAW_YCC' }
        @{ pv=43; time=17; state='depth='; flag='PV_DISABLE_MLAA' }
        @{ pv=619; time=16; state='depth=0.3200'; flag='PV_RAW_SHADOW' }
    )
    foreach ($case in $cases) {
        $id = $case.pv
        foreach ($pass in 'on','off') {
            $file = "atmosphere-$id-$pass.ppm"
            if ($pass -eq 'off') { [Environment]::SetEnvironmentVariable($case.flag,'1') }
            $log = & ./dsc-win.exe --pv3d-probe $id $case.time $file 2>&1
            if ($LASTEXITCODE -ne 0 -or !($log -match 'pv3d-probe OK') -or ($log -match 'GL error|failed|FAIL')) {
                throw "PV $id render failed. $($log | Select-Object -Last 4)"
            }
            if ($pass -eq 'on') {
                $state = $log -match '^\[FOG\]' | Select-Object -Last 1
                if (!$state -or $state -notlike "*$($case.state)*") { throw "PV $id unexpected state $state" }
            }
        }
        Remove-Item -LiteralPath "Env:$($case.flag)" -ErrorAction SilentlyContinue
        $a = [IO.File]::ReadAllBytes((Resolve-Path "atmosphere-$id-on.ppm").Path)
        $b = [IO.File]::ReadAllBytes((Resolve-Path "atmosphere-$id-off.ppm").Path)
        if ($a.Length -ne $b.Length -or $a.Length -lt 1024) { throw "PV $id invalid frames" }
        # Sample all channels using a stride coprime to RGB and the row length.
        $changed = 0
        for ($i=64; $i -lt $a.Length; $i+=53) {
            if ([Math]::Abs([int]$a[$i]-[int]$b[$i]) -ge 3) { $changed++ }
        }
        if (($case['clear'] -and $changed) -or (!$case['clear'] -and $changed -lt 40)) {
            throw "PV $id unexpected pixel difference $changed"
        }
        "PV $id $($case.flag) changed samples $changed"
    }
} finally {
    foreach ($flag in $flags) {
        if ($null -eq $old[$flag]) { Remove-Item -LiteralPath "Env:$flag" -ErrorAction SilentlyContinue }
        else { [Environment]::SetEnvironmentVariable($flag,$old[$flag]) }
    }
    Pop-Location
}
