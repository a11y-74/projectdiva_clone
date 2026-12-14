param(
    [string]$Viewer = "$PSScriptRoot\..\build-pc\diva-3d-pv.exe",
    [int]$Pv = 82,
    [double]$Seconds = 105,
    [string]$Rom
)

$ErrorActionPreference = 'Stop'
$viewerPath = (Resolve-Path -LiteralPath $Viewer).Path
$output = Split-Path $viewerPath
$time = $Seconds.ToString([Globalization.CultureInfo]::InvariantCulture)
$baseArgs = @('--pv', $Pv, '--time', $time, '--no-audio')
if ($Rom) { $baseArgs += @('--rom', $Rom) }
$reference = $null
Push-Location $output
try {
    foreach ($fps in 30, 60, 120) {
        $file = "pv${Pv}_t${time}_${fps}fps.png"
        $log = & $viewerPath @baseArgs --capture-fps $fps --screenshot $file 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'Screenshot .*: OK')) {
            throw "Capture failed at $fps fps. $log"
        }
        if (!($log -match ' [1-9][0-9]* OSAGE chains') -or !($log -match 'mikuVis=\((1,|0,1)')) {
            throw "No visible performer with loaded physics at $time s."
        }
        $hash = (Get-FileHash -LiteralPath $file).Hash
        Write-Output "$file $hash"
        if ($reference -and $hash -ne $reference) { throw "Frame differs at $fps fps." }
        $reference = $hash
    }
}
finally { Pop-Location }
