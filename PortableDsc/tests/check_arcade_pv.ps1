param([switch]$CheckExisting)
$ErrorActionPreference = 'Stop'
$cases = @(
    @(628,35,'\[LUCENCY\] hairtail_'),
    @(641,34,'\[STAGE_SKIN\] .*mobrin.*bones=28/28 frame=96\.00'),
    @(729,45,'\[SCENE\] field=13 stage=STGPV729S03'),
    @(213,175,'\[STAGE_SKIN\] .*tako.*bones=19/19'),
    @(724,78,'\[STAGE_DRAW\] .*eff_c_background frame=996\.00'),
    @(642,40,'\[STAGE_SKIN\] .*handkun.*bones=18/18 frame=126\.00'),
    @(629,42,'\[CONTOUR\] NPR draws=[1-9]'),
    @(248,55,'\[STAGE_DRAW\] .*secondline1 frame=50\.00'),
    @(723,54,'\[MOVIE_FRAME\] 53\.\d+ [1-9]'),
    @(82,25,'\[CONTOUR\] NPR draws=[1-9]')
)
$saved = @{}
Push-Location "$PSScriptRoot/../build-pc"
try {
    foreach ($flag in 'PV_TRACE','PV_TRACE_SCENE','PV_TRACE_TEXTURES') {
        $saved[$flag] = [Environment]::GetEnvironmentVariable($flag)
        [Environment]::SetEnvironmentVariable($flag,'1')
    }
    foreach ($case in $cases) {
        $id,$time,$pattern = $case
        if (!$CheckExisting) {
            & ./dsc-win.exe --pv3d-probe $id $time "arc$id.ppm" *> "arc$id.log"
            if ($LASTEXITCODE) { throw "PV $id failed to render" }
        }
        $log = Get-Content "arc$id.log"
        if (($log -match '^\[ROM\]').Count -ne 1 -or !($log -match '^\[ROM\].*SBZV_6\.00[/\\]rom$') -or
            !($log -match 'mounted mod roots=1$') -or !($log -match "pv3d-probe OK: PV 0?$id @ $time\.00s") -or
            ($log -match 'GL error|-> missing|misses=[1-9]|failed') -or !($log -match $pattern)) {
            throw "Review arc$id.log for $pattern"
        }
        "PV $id at $time s OK"
    }
} finally {
    foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key,$saved[$key]) }
    Pop-Location
}
