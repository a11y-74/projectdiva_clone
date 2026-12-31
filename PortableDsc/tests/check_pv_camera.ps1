param(
    [string]$Viewer = "$PSScriptRoot\..\build-pc\diva-3d-pv.exe",
    [string]$Rom
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Viewer).Path
$baseArgs = @('--pv','629','--no-audio','--capture-fps','60')
if ($Rom) { $baseArgs += @('--rom',$Rom) }
$previous = $env:PV_TRACE_CAMERA
Push-Location (Split-Path $exe)
try {
    $env:PV_TRACE_CAMERA = '1'
    foreach ($t in '41.5','42','43.1') {
        $log = & $exe @baseArgs --time $t --screenshot "camera-629-$t.png" 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'Screenshot .*: OK')) { throw "Capture failed at $t" }
        $samples = @($log | Where-Object { $_ -match '^\[CAM\]' })
        if ($samples.Count -ne 31) { throw "Missing camera samples at $t" }
        $prev = $null
        $motion = 0.0
        foreach ($line in $samples) {
            $up = @(($line -split ' up=')[1].Split(',') | ForEach-Object { [double]::Parse($_,[cultureinfo]::InvariantCulture) })
            if ($up.Count -ne 3) { throw "Invalid camera trace $line" }
            if ($prev) {
                $d2 = 0.0
                foreach ($i in 0..2) { $d2 += [math]::Pow($up[$i]-$prev[$i],2) }
                if (![double]::IsNaN($d2) -and $d2 -lt 0.25) { $motion += [math]::Sqrt($d2) }
                else { throw "Camera axis discontinuity at $line" }
            }
            $prev = $up
        }
        if ($t -eq '41.5' -and ($motion -lt 0.19 -or $motion -gt 0.25)) { throw "Incorrect overhead rotation $motion" }
        if ($t -eq '43.1' -and $motion -gt 0.0001) { throw 'Authored hold is moving' }
        Write-Output "PV 629 t=$t camera samples=$($samples.Count) accumulated change=$motion"
    }
} finally {
    $env:PV_TRACE_CAMERA = $previous
    Pop-Location
}
