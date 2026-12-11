param([string]$ModRoot)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build-pc\dsc-ui-test.exe'
if (-not $ModRoot) {
    Push-Location $PSScriptRoot
    try { & $exe --mod-list mods.txt '../AndroidPort/app/src/main/assets/dev_rom' }
    finally { Pop-Location }
} else {
    Push-Location -LiteralPath $ModRoot
    try { & $exe --mod . }
    finally { Pop-Location }
}
if ($LASTEXITCODE -ne 0) { throw "Mod validation failed ($LASTEXITCODE)" }
