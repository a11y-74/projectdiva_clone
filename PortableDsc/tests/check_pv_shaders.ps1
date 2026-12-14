param(
    [string]$Viewer = "$PSScriptRoot\..\build-pc\diva-3d-pv.exe",
    [string]$Rom
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$exe = (Resolve-Path -LiteralPath $Viewer).Path
$baseArgs = @('--pv','629','--no-audio')
if ($Rom) { $baseArgs += @('--rom',$Rom) }
Push-Location (Split-Path $exe)
try {
    foreach ($t in '34','42.7','75','106') {
        $path = "shader-629-$t.png"
        $log = & $exe @baseArgs --time $t --screenshot $path 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'Screenshot .*: OK')) { throw "$t capture failed. $log" }
        $im = [Drawing.Bitmap]::new((Resolve-Path -LiteralPath $path).Path)
        try {
            $green = $gray = $pink = $teal = $orange = $count = 0
            for ($y=0; $y -lt $im.Height; $y+=6) {
                for ($x=0; $x -lt $im.Width; $x+=6) {
                    $c = $im.GetPixel($x,$y)
                    $count++
                    if ($c.R -gt 120 -and $c.G -gt 140 -and $c.G-$c.B -gt 50 -and $c.G -gt $c.R) { $green++ }
                    if ($c.R -gt 160 -and $c.R -lt 235 -and [math]::Abs($c.G-$c.R) -lt 4 -and [math]::Abs($c.B-$c.R) -lt 4) { $gray++ }
                    if ($c.R -gt 185 -and $c.B -gt 180 -and $c.R-$c.G -gt 55) { $pink++ }
                    if ($c.G-$c.R -gt 32 -and $c.B-$c.R -gt 20 -and $c.G -lt 140) { $teal++ }
                    if ($c.R -gt 130 -and $c.R-$c.G -gt 55 -and $c.G-$c.B -gt 18) { $orange++ }
                }
            }
            Write-Output "t=$t samples=$count green=$green gray=$gray pink=$pink teal=$teal orange=$orange"
            if ($t -eq '42.7' -and $green -lt $count*0.4) { throw 'WALL_GREEN shared texture regression' }
            if ($t -eq '75' -and ($gray -lt $count*0.25 -or $pink -lt $count*0.20)) { throw 'Depth fog or tone mapping regression' }
            if ($t -eq '34' -and $teal -lt $count*0.04) { throw 'NPR hair missing or washed out' }
            if ($t -eq '106' -and $orange -lt $count*0.01) { throw 'Star texture frame mismatch' }
        } finally { $im.Dispose() }
    }
} finally { Pop-Location }
