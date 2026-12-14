# Builds the standalone Project DIVA 3D PV background & character viewer (diva-3d-pv.exe).
param(
    [string]$Zig,
    [ValidatePattern('^[a-zA-Z0-9_-]+$')]
    [string]$OutputName = 'diva-3d-pv'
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

$outDir = Join-Path $PSScriptRoot 'build-pc'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$zlibObj = Join-Path $outDir 'comfy_zlib.lib'
if (-not (Test-Path $zlibObj)) {
    $zlibSources = @(
        (Join-Path $root 'engine\Dependencies\zlib\src\adler32.c'),
        (Join-Path $root 'engine\Dependencies\zlib\src\crc32.c'),
        (Join-Path $root 'engine\Dependencies\zlib\src\inffast.c'),
        (Join-Path $root 'engine\Dependencies\zlib\src\inflate.c'),
        (Join-Path $root 'engine\Dependencies\zlib\src\inftrees.c'),
        (Join-Path $root 'engine\Dependencies\zlib\src\zutil.c')
    )
    $zlibInc = "-I$(Join-Path $root 'engine\Dependencies\zlib\include')"
    Push-Location $outDir
    try {
        & $Zig build-lib -static -lc -O ReleaseFast --name comfy_zlib $zlibInc @zlibSources
        if ($LASTEXITCODE -ne 0) { throw "comfy_zlib build failed ($LASTEXITCODE)" }
    } finally { Pop-Location }
}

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

$sources = @(
    (Join-Path $PSScriptRoot 'src\diva_3d_pv_main.cpp'),
    (Join-Path $PSScriptRoot 'src\Diva3DRenderer.cpp'),
    (Join-Path $PSScriptRoot 'src\Dsc.cpp'),
    (Join-Path $PSScriptRoot 'src\TextureDecode.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableComfyPlatform.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableRenderer2D.cpp'),
    (Join-Path $PSScriptRoot 'src\DesktopGlRender2DBackend.cpp'),
    (Join-Path $PSScriptRoot 'src\PortableCamera2D.cpp'),
    (Join-Path $PSScriptRoot 'src\ButtonAudio.cpp'),
    (Join-Path $PSScriptRoot 'src\WinMediaPlayer.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth3D\ObjSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth3D\ObjSetFile.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSetFile.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetUtil.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\SprSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\Auth2D\Font\FontMap.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Graphics\TexSet.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Archive\FArc.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\FileSection.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\MemoryStream.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\MemoryWriteStream.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\Manipulator\StreamReader.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\IO\Stream\Manipulator\StreamWriter.cpp'),
    (Join-Path $root 'engine\ComfyLib\src\Misc\StringParseHelper.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\AetRenderer.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\FontRenderer.cpp'),
    (Join-Path $root 'engine\ComfyEngine\src\Render\Core\Renderer2D\Detail\SpriteBatchData.cpp')
)

$outExe = Join-Path $outDir "$OutputName.exe"
Write-Host "Building $outExe ..."
$flags = @('-std=c++17', '-O2', '-fms-extensions', '-Wno-abstract-final-class', '-Wno-switch', '-Wno-deprecated-declarations') + $includes
$libs = @('-luser32', '-lgdi32', '-lwinmm', '-lopengl32', '-lbcrypt', '-lmfplat', '-lmfreadwrite', '-lmfuuid', '-lole32', '-lshell32')
& $Zig c++ @flags @sources $zlibObj @libs -o $outExe
if ($LASTEXITCODE -ne 0) { throw "diva-3d-pv.exe build failed ($LASTEXITCODE)" }
Get-Item $outExe | Select-Object Name, Length, LastWriteTime
