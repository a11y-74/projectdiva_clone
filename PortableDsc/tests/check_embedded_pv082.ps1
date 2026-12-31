param([switch]$FullRun)
$ErrorActionPreference = 'Stop'
$flags = 'PV_TRACE','PV_TRACE_SCENE','PV_VALIDATE_RIG','PV_VALIDATE_FT','PV_PROBE_FROM_START'
$old = @{}
Push-Location "$PSScriptRoot\..\build-pc"
try {
    foreach ($flag in $flags) {
        $old[$flag] = [Environment]::GetEnvironmentVariable($flag)
        [Environment]::SetEnvironmentVariable($flag, '1')
    }
    if (!$FullRun) { $env:PV_PROBE_FROM_START = $null }
    $times = if ($FullRun) { '186.65' } else { '25','35','105' }
    foreach ($t in $times) {
        $path = "embedded-082-$t.ppm"
        $log = & ./dsc-win.exe --pv3d-probe 82 $t $path 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'pv3d-probe OK: PV 082') -or
            ($log -match 'GL error|failed|FAIL|draws=0$')) { throw "Probe failed at $t" }
        foreach ($pattern in 'linked 255/255 variants','linked 80/80 base programs',
                 'material hair_npr1\d+ active','material skin_default\d+ active',
                 'actor=0 clips=\d+ face=48 eyelids=47 mouth=1094',
                 'actor=1 clips=\d+ face=22 eyelids=20 mouth=1094') {
            if (!($log -match $pattern)) { throw "Missing $pattern at $t" }
        }
        if (@($log -match '66 OSAGE chains \(66 with ext_skp params\)').Count -ne 2 -or
            @($log -match 'OSG cross-links: 38').Count -ne 2) { throw "Incomplete physical rig at $t" }
        $ticks = @($log -match '^\[RIG\].*OK').Count
        if ($FullRun) {
            if ($ticks -lt 18000 -or @($log -match '^\[SCENE\]').Count -lt 11200) { throw 'Incomplete PV' }
            foreach ($stage in 61,62,63) {
                if (!($log -match "stage=STGPV082S$stage ")) { throw "Missing stage $stage" }
            }
        } else {
            # White vertex colour used to erase the painted backdrop in these regions.
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            $header = [Text.Encoding]::ASCII.GetString($ppm,0,48)
            if ($header -notmatch '^P6\s+(\d+) (\d+)\s+255\n') { throw 'Invalid PPM' }
            $w = [int]$Matches[1]
            $h = [int]$Matches[2]
            $offset = $Matches[0].Length
            $colored = 0
            for ($y=0; $y -lt $h; $y+=6) {
                for ($x=0; $x -lt $w; $x+=6) {
                    $i = $offset + 3*($x+$w*$y)
                    if ([math]::Abs([int]$ppm[$i]-[int]$ppm[$i+2]) -gt 20) { $colored++ }
                }
            }
            if ($t -in '35','105' -and $colored -lt $w*$h/36*0.25) { throw "Lost stage colours at $t" }
        }
        Write-Output "Embedded PV 082 t=$t rig checks=$ticks"
    }
} finally {
    foreach ($flag in $flags) { [Environment]::SetEnvironmentVariable($flag,$old[$flag]) }
    Pop-Location
}
