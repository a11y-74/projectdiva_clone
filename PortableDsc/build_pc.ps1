# Builds and optionally runs the portable DSC + ComfyEngine core on Windows.
#
#   .\build_pc.ps1              # build dsc-test.exe, dsc-inspect.exe, dsc-play.exe
#   .\build_pc.ps1 -Run         # also run synthetic tests, real chart, dev_rom SFX/AET/renderer tests
#
# Requires a Zig toolchain (https://ziglang.org/download/). Pass -Zig <path>,
# set $env:ZIG, or have `zig` on PATH.
param(
    [string]$Zig,
    [switch]$Run,
    [switch]$UiOnly,
    [switch]$WinOnly,
    [ValidatePattern('^[a-zA-Z0-9_-]+\.exe$')][string]$WinExeName = 'dsc-win.exe'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$env:ZIG_GLOBAL_CACHE_DIR = 'C:\Users\Public\zig\cache'
$env:ZIG_LOCAL_CACHE_DIR = 'C:\Users\Public\zig\local_cache'
New-Item -ItemType Directory -Force -Path $env:ZIG_GLOBAL_CACHE_DIR, $env:ZIG_LOCAL_CACHE_DIR | Out-Null

if (-not $Zig) { $Zig = $env:ZIG }
if (-not $Zig) {
    $onPath = Get-Command zig -ErrorAction SilentlyContinue
    if ($onPath) { $Zig = $onPath.Source }
}
if (-not $Zig) {
    foreach ($candidate in @(
        'C:\Users\Public\zig\zig-x86_64-windows-0.14.1\zig.exe',
        (Join-Path $env:LOCALAPPDATA 'Temp\opencode\zig-x86_64-windows-0.14.1\zig.exe')
    )) {
        if (Test-Path $candidate) { $Zig = $candidate; break }
    }
}
if (-not $Zig -or -not (Test-Path $Zig)) {
    throw 'zig.exe was not found. Pass -Zig <path>, set $env:ZIG, or add zig to PATH.'
}

$zlibSources = @(
    (Join-Path $root 'engine\Dependencies\zlib\src\adler32.c'),
    (Join-Path $root 'engine\Dependencies\zlib\src\crc32.c'),
    (Join-Path $root 'engine\Dependencies\zlib\src\inffast.c'),
    (Join-Path $root 'engine\Dependencies\zlib\src\inflate.c'),
    (Join-Path $root 'engine\Dependencies\zlib\src\inftrees.c'),
    (Join-Path $root 'engine\Dependencies\zlib\src\zutil.c')
)

$sources = @(
    (Join-Path $PSScriptRoot 'src\Dsc.cpp'),
    (Join-Path $PSScriptRoot 'src\Gameplay.cpp'),
    (Join-Path $PSScriptRoot 'src\ChartImport.cpp'),
    (Join-Path $PSScriptRoot 'src\PlayPairs.cpp'),
    (Join-Path $PSScriptRoot 'src\PlaySession.cpp'),
    (Join-Path $PSScriptRoot 'src\ButtonAudio.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableComfyPlatform.cpp'),
    (Join-Path $PSScriptRoot 'src\TextureDecode.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableRenderer2D.cpp'),
    (Join-Path $PSScriptRoot 'src\SoftwareRender2DBackend.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableTargetRenderHelper.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableSfxEngine.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableRenderSession.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableCamera2D.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableChrome.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableFArc.cpp'),
    (Join-Path $PSScriptRoot 'src\ModSongPack.cpp'),
    (Join-Path $PSScriptRoot 'src\UsmDemux.cpp'),
    (Join-Path $PSScriptRoot 'src\MenuMusic.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSetFile.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetUtil.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\SprSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\TexSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Font\FontMap.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Database\Game\GmBtnSfxDB.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Database\Game\GmPvListDB.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Database\SprDB.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Database\SfxDB.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\FileSection.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\MemoryStream.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\MemoryWriteStream.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\Manipulator\StreamReader.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\Manipulator\StreamWriter.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Misc\StringParseHelper.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\AetRenderer.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\FontRenderer.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\Detail\SpriteBatchData.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Audio\Decoder\Detail\HevagDecoder.cpp'),
    (Join-Path $root 'engine\ComfyStudio\src\Editor\Chart\SortedTempoMap.cpp'),
    (Join-Path $root 'engine\ComfyStudio\src\Editor\Chart\SortedTargetList.cpp'),
    (Join-Path $root 'engine\ComfyStudio\src\Editor\Chart\RenderWindow\TargetRenderHelperEx.cpp')
)

$includes = @(
    "-I$(Join-Path $PSScriptRoot 'include')",
    "-I$(Join-Path $PSScriptRoot 'src')",
    "-I$(Join-Path $root 'engine\ComfyLib\src')",
    "-I$(Join-Path $root 'engine\ComfyEngine\src')",
    "-I$(Join-Path $root 'engine\ComfyStudio\src')",
    "-I$(Join-Path $root 'engine\Dependencies\glm\include')",
    "-I$(Join-Path $root 'engine\Dependencies\zlib\include')",
    "-I$(Join-Path $root 'engine\Dependencies\stb\include')",
    "-I$(Join-Path $root 'engine\Dependencies\dr_libs')"
)

$common = @('-std=c++17', '-O3', '-DNDEBUG', '-march=x86_64_v2', '-ffunction-sections', '-fdata-sections', '-fms-extensions', '-Wno-abstract-final-class', '-Wno-switch', '-Wno-deprecated-declarations') + $includes
$linkFlags = @('-Wl,--gc-sections')
$outDir = Join-Path $PSScriptRoot 'build-pc'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$music = Join-Path $root 'AndroidPort\app\src\main\apk_assets\music'
if (Test-Path $music) {
    $musicOut = New-Item -ItemType Directory -Force -Path (Join-Path $outDir 'assets/music')
    Copy-Item -Force -Path (Join-Path $music '*.mp3') -Destination $musicOut.FullName
}


$zlibObj = Join-Path $outDir 'comfy_zlib.lib'
if (-not $WinOnly -or -not (Test-Path $zlibObj)) {
    Write-Host "Building $zlibObj"
    $zlibInc = "-I$(Join-Path $root 'engine\Dependencies\zlib\include')"
    Push-Location $outDir
    try {
        & $Zig build-lib -static -lc -O ReleaseFast --name comfy_zlib $zlibInc @zlibSources
        if ($LASTEXITCODE -ne 0) { throw "comfy_zlib build failed ($LASTEXITCODE)" }
    }
    finally {
        Pop-Location
    }
}

$coreLib = Join-Path $outDir 'comfy_dsc.lib'
$objDir = Join-Path $outDir 'obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null
Write-Host "Building $coreLib (compiling shared engine sources once)"
$objFiles = New-Object System.Collections.Generic.List[string]
$idx = 0
foreach ($src in $sources) {
    $baseName = [System.IO.Path]::GetFileNameWithoutExtension($src)
    $objPath = Join-Path $objDir ("{0:D2}_{1}.o" -f $idx, $baseName)
    $objFiles.Add($objPath)
    & $Zig c++ -c @common $src -o $objPath
    if ($LASTEXITCODE -ne 0) { throw "Failed compiling $src ($LASTEXITCODE)" }
    $idx++
}
if (Test-Path $coreLib) { Remove-Item -Force $coreLib }
& $Zig ar rcs $coreLib @objFiles
if ($LASTEXITCODE -ne 0) { throw "comfy_dsc.lib archive failed ($LASTEXITCODE)" }

if ($UiOnly) {
    & $Zig c++ @common (Join-Path $PSScriptRoot 'tests\ui_test.cpp') $coreLib $zlibObj @linkFlags -o (Join-Path $outDir 'dsc-ui-test.exe')
    if ($LASTEXITCODE -ne 0) { throw "dsc-ui-test build failed ($LASTEXITCODE)" }
    & $Zig c++ @common (Join-Path $PSScriptRoot 'tests\chrome_test.cpp') $coreLib $zlibObj @linkFlags -o (Join-Path $outDir 'dsc-chrome-test.exe')
    if ($LASTEXITCODE -ne 0) { throw "dsc-chrome-test build failed ($LASTEXITCODE)" }
    return
}

$winExe = Join-Path $outDir $WinExeName
if (-not $WinOnly) {
    $testExe = Join-Path $outDir 'dsc-test.exe'
    Write-Host "Building $testExe"
    & $Zig c++ @common (Join-Path $PSScriptRoot 'tests\test.cpp') $coreLib $zlibObj @linkFlags -o $testExe
    if ($LASTEXITCODE -ne 0) { throw "dsc-test build failed ($LASTEXITCODE)" }

    $inspectExe = Join-Path $outDir 'dsc-inspect.exe'
    Write-Host "Building $inspectExe"
    & $Zig c++ @common (Join-Path $PSScriptRoot 'src\main.cpp') $coreLib $zlibObj @linkFlags -o $inspectExe
    if ($LASTEXITCODE -ne 0) { throw "dsc-inspect build failed ($LASTEXITCODE)" }

    $playExe = Join-Path $outDir 'dsc-play.exe'
    Write-Host "Building $playExe"
    & $Zig c++ @common (Join-Path $PSScriptRoot 'src\play_harness.cpp') $coreLib $zlibObj @linkFlags -o $playExe
    if ($LASTEXITCODE -ne 0) { throw "dsc-play build failed ($LASTEXITCODE)" }

    $uiExe = Join-Path $outDir 'dsc-ui-test.exe'
    Write-Host "Building $uiExe"
    & $Zig c++ @common (Join-Path $PSScriptRoot 'tests\ui_test.cpp') $coreLib $zlibObj @linkFlags -o $uiExe
    if ($LASTEXITCODE -ne 0) { throw "dsc-ui-test build failed ($LASTEXITCODE)" }
}

Write-Host "Building $winExe"
$winSources = @(
    (Join-Path $PSScriptRoot 'src\DesktopGlRender2DBackend.cpp'),
    (Join-Path $PSScriptRoot 'src\Diva3DRenderer.cpp'),
    (Join-Path $PSScriptRoot 'src\Diva3DPvPlayer.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth3D\ObjSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth3D\ObjSetFile.cpp'),
    (Join-Path $PSScriptRoot 'src\WinMediaPlayer.cpp'),
    (Join-Path $PSScriptRoot 'src\win_launcher.cpp')
)
$winLibs = @('-luser32', '-lgdi32', '-lwinmm', '-lopengl32', '-lbcrypt', '-lmfplat', '-lmfreadwrite', '-lmfuuid', '-lole32', '-lcomdlg32', '-lshell32', '-ldinput8', '-ldxguid')
& $Zig c++ @common @winSources $coreLib $zlibObj @linkFlags @winLibs -o $winExe
if ($LASTEXITCODE -ne 0) { throw "dsc-win build failed ($LASTEXITCODE)" }

if ($Run) {
    Write-Host 'Running synthetic parser/gameplay tests'
    & $testExe
    if ($LASTEXITCODE -ne 0) { throw "synthetic tests failed ($LASTEXITCODE)" }

    $fixture = Join-Path $root 'AndroidPort\app\src\main\assets\pv_096_extreme.dsc'
    $devRom = Join-Path $root 'AndroidPort\app\src\main\assets\dev_rom'
    $samplePng = Join-Path $outDir 'comfy_frame_sample.png'
    if (Test-Path $fixture) {
        Write-Host "Running real chart + ComfyEngine dev_rom tests: $fixture"
        if (Test-Path $devRom) {
            & $testExe $fixture $devRom $samplePng
        }
        else {
            & $testExe $fixture
        }
        if ($LASTEXITCODE -ne 0) { throw "real chart tests failed ($LASTEXITCODE)" }
        if (Test-Path (Join-Path $devRom 'gm_pv_list_tbl.farc')) {
            Write-Host 'Frontend EN/JP renders and language-reload pixel regression'
            & $uiExe $devRom (Join-Path $outDir 'frontend')
            if ($LASTEXITCODE -ne 0) { throw "frontend UI tests failed ($LASTEXITCODE)" }
        }
        Write-Host 'Chart summary'
        & $inspectExe $fixture | Select-Object -First 1
        Write-Host 'Full playtest render/sound harness'
        if (Test-Path $devRom) {
            & $playExe $fixture $devRom
        }
        else {
            & $playExe $fixture
        }
        if ($LASTEXITCODE -ne 0) { throw "play harness failed ($LASTEXITCODE)" }
        Write-Host 'Launcher OGG/MP4/dev_rom self-test'
        & $winExe --test
        if ($LASTEXITCODE -ne 0) { throw "win launcher self-test failed ($LASTEXITCODE)" }
        Write-Host 'Launcher GUI/OpenGL/audio/video smoke test'
        & $winExe --smoke
        if ($LASTEXITCODE -ne 0) { throw "win launcher GUI smoke failed ($LASTEXITCODE)" }
    }
    else {
        Write-Host "Fixture not found, skipping real chart test: $fixture"
    }
}
