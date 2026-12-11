param(
    [Parameter(Mandatory = $true)]
    [string] $RomPath,
    [string] $Apk = "$PSScriptRoot/app/build/outputs/apk/release/app-release.apk"
)

$ErrorActionPreference = 'Stop'
$rom = (Resolve-Path -LiteralPath $RomPath).Path
$apkFile = (Resolve-Path -LiteralPath $Apk).Path
if (-not (Test-Path -LiteralPath (Join-Path $rom 'script') -PathType Container) -or
    -not (Get-ChildItem -LiteralPath $rom -Filter '*_pv_db.txt' -File)) {
    throw "RomPath must point to the rom directory containing script/ and *_pv_db.txt"
}

$adb = (Get-Command adb -ErrorAction Stop).Source
$devices = & $adb devices
if (@($devices | Select-String '^\S+\s+device$').Count -ne 1) {
    throw "Connect exactly one authorized Android device (adb devices)."
}

& $adb install -r $apkFile
if ($LASTEXITCODE -ne 0) { throw 'APK installation failed' }

# The app-owned external directory is accessible to both the Android app and adb.
$destination = '/sdcard/Android/data/org.comfy.port/files/rom'
& $adb shell mkdir -p $destination
if ($LASTEXITCODE -ne 0) { throw 'Cannot create game data directory on the device' }

Write-Host "Copying the full song pack (~10 GB); this can take a while..."
& $adb push "$rom/." "$destination/"
if ($LASTEXITCODE -ne 0) { throw 'Game data copy failed' }
Write-Host "Installed. Start Comfy Game on your phone."
