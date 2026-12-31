param(
    [string]$ZigPath = 'C:\Users\Public\zig\zig-x86_64-windows-0.14.1\zig.exe',
    [string]$LldPath = 'C:\Users\Public\lld\ld64.lld.exe',
    [string]$SdkPath = 'C:\Users\Public\ios-sdk\iPhoneOS16.5.sdk',
    [string]$VpxInstallDir = 'C:\Users\Public\ios-libvpx\install',
    [string]$FfmpegDir = 'C:\Users\Public\ios-ffmpeg',
    [string]$OutputIpa = '',
    [int]$Jobs = 0,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $OutputIpa) {
    $OutputIpa = Join-Path $repoRoot 'ProjectDivaFT-iOS.ipa'
}
if ($Jobs -le 0) {
    $Jobs = [Math]::Max(2, [Math]::Min(8, [Environment]::ProcessorCount))
}

if (-not (Test-Path $ZigPath)) { throw "Zig not found at $ZigPath" }
if (-not (Test-Path $LldPath)) {
    foreach ($cand in @('C:\Program Files\LLVM\bin\ld64.lld.exe', 'C:\Users\Public\pdiva_vpx_build\bin\ld64.lld.exe')) {
        if (Test-Path $cand) { $LldPath = $cand; break }
    }
}
if (-not (Test-Path $LldPath)) { throw "ld64.lld not found at $LldPath" }
if (-not (Test-Path "$SdkPath\SDKSettings.json")) {
    foreach ($cand in @('C:\Users\Public\pdiva_ios_sdk\iPhoneOS16.5.sdk')) {
        if (Test-Path "$cand\SDKSettings.json") { $SdkPath = $cand; break }
    }
}
if (-not (Test-Path "$SdkPath\SDKSettings.json")) { throw "iPhoneOS SDK not found at $SdkPath" }
if (-not (Test-Path (Join-Path $VpxInstallDir 'lib\libvpx.a'))) {
    foreach ($cand in @('C:\Users\Public\pdiva_vpx_build\install')) {
        if (Test-Path (Join-Path $cand 'lib\libvpx.a')) { $VpxInstallDir = $cand; break }
    }
}
$vpxLib = Join-Path $VpxInstallDir 'lib\libvpx.a'
$vpxInc = Join-Path $VpxInstallDir 'include'
if (-not (Test-Path $vpxLib)) { throw "libvpx.a not found at $vpxLib" }
$avformatLib = Join-Path $FfmpegDir 'lib\libavformat.a'
$avcodecLib  = Join-Path $FfmpegDir 'lib\libavcodec.a'
$swresLib    = Join-Path $FfmpegDir 'lib\libswresample.a'
$avutilLib   = Join-Path $FfmpegDir 'lib\libavutil.a'
$hasFlatFfmpeg = (Test-Path $avformatLib) -and (Test-Path $avcodecLib) -and (Test-Path $avutilLib)
if (-not $hasFlatFfmpeg) {
    $avformatLib = Join-Path $FfmpegDir 'avformat\avformat.xcframework\ios-arm64\libavformat.a'
    $avcodecLib  = Join-Path $FfmpegDir 'avcodec\avcodec.xcframework\ios-arm64\libavcodec.a'
    $swresLib    = Join-Path $FfmpegDir 'swresample\swresample.xcframework\ios-arm64\libswresample.a'
    $avutilLib   = Join-Path $FfmpegDir 'avutil\avutil.xcframework\ios-arm64\libavutil.a'
}
$hasFfmpeg = (Test-Path $avformatLib) -and (Test-Path $avcodecLib) -and (Test-Path $avutilLib)
$ffmpegIncs = if ($hasFlatFfmpeg) {
    @((Join-Path $FfmpegDir 'include'))
} elseif ($hasFfmpeg) {
    @(
        (Join-Path $FfmpegDir 'avformat\avformat.xcframework\ios-arm64\Headers'),
        (Join-Path $FfmpegDir 'avcodec\avcodec.xcframework\ios-arm64\Headers'),
        (Join-Path $FfmpegDir 'avutil\avutil.xcframework\ios-arm64\Headers')
    )
} else {
    Write-Host "FFmpeg iOS static libs not found at $FfmpegDir; building without optional WMV FFmpeg fallback."
    @()
}

$zigInc = Join-Path (Split-Path $ZigPath -Parent) 'lib\include'
$buildRoot = 'C:\Users\Public\ios-build-pdft'
$objDir = Join-Path $buildRoot 'obj'
$stageDir = Join-Path $buildRoot 'stage'
$env:ZIG_LOCAL_CACHE_DIR = 'C:\Users\Public\zig-ios-cache'
$env:ZIG_GLOBAL_CACHE_DIR = 'C:\Users\Public\zig-ios-cache'

if ($Clean -and (Test-Path $objDir)) {
    Remove-Item -Recurse -Force $objDir
}
New-Item -ItemType Directory -Force -Path $objDir, $stageDir, $env:ZIG_LOCAL_CACHE_DIR | Out-Null

$cSources = @(
    'engine\Dependencies\zlib\src\adler32.c',
    'engine\Dependencies\zlib\src\crc32.c',
    'engine\Dependencies\zlib\src\inffast.c',
    'engine\Dependencies\zlib\src\inflate.c',
    'engine\Dependencies\zlib\src\inftrees.c',
    'engine\Dependencies\zlib\src\zutil.c'
)

$cppSources = @(
    'PortableDsc\src\Diva3DPvPlayer.cpp',
    'PortableDsc\src\Diva3DRenderer.cpp',
    'PortableDsc\src\UsmDemux.cpp',
    'engine\ComfyLib\src\Graphics\Auth3D\ObjSet.cpp',
    'engine\ComfyLib\src\Graphics\Auth3D\ObjSetFile.cpp',
    'PortableDsc\src\Dsc.cpp',
    'PortableDsc\src\Gameplay.cpp',
    'PortableDsc\src\ChartImport.cpp',
    'PortableDsc\src\PlayPairs.cpp',
    'PortableDsc\src\PlaySession.cpp',
    'PortableDsc\src\ButtonAudio.cpp',
    'PortableDsc\src\PortableComfyPlatform.cpp',
    'PortableDsc\src\TextureDecode.cpp',
    'PortableDsc\src\PortableRenderer2D.cpp',
    'PortableDsc\src\SoftwareRender2DBackend.cpp',
    'PortableDsc\src\PortableTargetRenderHelper.cpp',
    'PortableDsc\src\PortableSfxEngine.cpp',
    'PortableDsc\src\PortableRenderSession.cpp',
    'PortableDsc\src\PortableCamera2D.cpp',
    'PortableDsc\src\PortableChrome.cpp',
    'PortableDsc\src\PortableFArc.cpp',
    'PortableDsc\src\ModSongPack.cpp',
    'PortableDsc\src\MenuMusic.cpp',
    'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSet.cpp',
    'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetSetFile.cpp',
    'engine\ComfyLib\src\Graphics\Auth2D\Aet\AetUtil.cpp',
    'engine\ComfyLib\src\Graphics\Auth2D\SprSet.cpp',
    'engine\ComfyLib\src\Graphics\TexSet.cpp',
    'engine\ComfyLib\src\Graphics\Auth2D\Font\FontMap.cpp',
    'engine\ComfyLib\src\Database\Game\GmBtnSfxDB.cpp',
    'engine\ComfyLib\src\Database\Game\GmPvListDB.cpp',
    'engine\ComfyLib\src\Database\SprDB.cpp',
    'engine\ComfyLib\src\Database\SfxDB.cpp',
    'engine\ComfyLib\src\IO\Stream\FileSection.cpp',
    'engine\ComfyLib\src\IO\Stream\MemoryStream.cpp',
    'engine\ComfyLib\src\IO\Stream\MemoryWriteStream.cpp',
    'engine\ComfyLib\src\IO\Stream\Manipulator\StreamReader.cpp',
    'engine\ComfyLib\src\IO\Stream\Manipulator\StreamWriter.cpp',
    'engine\ComfyLib\src\Misc\StringParseHelper.cpp',
    'engine\ComfyEngine\src\Render\Core\Renderer2D\AetRenderer.cpp',
    'engine\ComfyEngine\src\Render\Core\Renderer2D\FontRenderer.cpp',
    'engine\ComfyEngine\src\Render\Core\Renderer2D\Detail\SpriteBatchData.cpp',
    'engine\ComfyEngine\src\Audio\Decoder\Detail\HevagDecoder.cpp',
    'engine\ComfyStudio\src\Editor\Chart\SortedTempoMap.cpp',
    'engine\ComfyStudio\src\Editor\Chart\SortedTargetList.cpp',
    'engine\ComfyStudio\src\Editor\Chart\RenderWindow\TargetRenderHelperEx.cpp',
    'iOS\Layout.cpp',
    'iOS\VorbisDecode.cpp',
    'iOS\VideoQuad.cpp',
    'iOS\UsmVideo.cpp',
    'iOS\UsmPlayer.cpp',
    'iOS\GameRuntime.cpp',
    'AndroidPort\app\src\main\cpp\Gles3Render2DBackend.cpp'
)

$objcxxSources = @(
    'iOS\main.mm',
    'iOS\AppDelegate.mm',
    'iOS\GameViewController.mm',
    'iOS\EAGLView.mm',
    'iOS\FileSystem_iOS.mm',
    'iOS\AudioUnitPlayer.mm',
    'iOS\VideoPlayer.mm',
    'iOS\MobileStageVideo.mm'
)

$incDirs = @(
    (Join-Path $repoRoot 'PortableDsc\include'),
    (Join-Path $repoRoot 'PortableDsc\src'),
    (Join-Path $repoRoot 'engine\ComfyLib\src'),
    (Join-Path $repoRoot 'engine\ComfyEngine\src'),
    (Join-Path $repoRoot 'engine\ComfyStudio\src'),
    (Join-Path $repoRoot 'engine\Dependencies\glm\include'),
    (Join-Path $repoRoot 'engine\Dependencies\stb\include'),
    (Join-Path $repoRoot 'engine\Dependencies\dr_libs'),
    (Join-Path $repoRoot 'engine\Dependencies\zlib\include'),
    (Join-Path $repoRoot 'iOS'),
    (Join-Path $repoRoot 'AndroidPort\app\src\main\cpp'),
    $vpxInc
) + $ffmpegIncs

$commonIncFlags = @()
foreach ($d in $incDirs) {
    $commonIncFlags += @('-I', $d)
}

$allItems = @()
$idx = 0
foreach ($rel in $cSources) {
    $idx++
    $allItems += @{ Index = $idx; Kind = 'c'; Rel = $rel; Full = (Join-Path $repoRoot $rel) }
}
foreach ($rel in $cppSources) {
    $idx++
    $allItems += @{ Index = $idx; Kind = 'cpp'; Rel = $rel; Full = (Join-Path $repoRoot $rel) }
}
foreach ($rel in $objcxxSources) {
    $idx++
    $allItems += @{ Index = $idx; Kind = 'mm'; Rel = $rel; Full = (Join-Path $repoRoot $rel) }
}

Write-Host "Compiling $($allItems.Count) translation units for arm64-apple-ios15.0 (Release -O3)..."
$headerDirs = @(
    (Join-Path $repoRoot 'PortableDsc\src'),
    (Join-Path $repoRoot 'iOS')
)
$newestHeaderUtc = [DateTime]::MinValue
foreach ($hd in $headerDirs) {
    if (Test-Path $hd) {
        Get-ChildItem $hd -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in @('.h', '.hpp', '.inc') } | ForEach-Object {
            if ($_.LastWriteTimeUtc -gt $newestHeaderUtc) { $newestHeaderUtc = $_.LastWriteTimeUtc }
        }
    }
}
$objs = @()
$compiledCount = 0
foreach ($item in $allItems) {
    $base = [System.IO.Path]::GetFileNameWithoutExtension($item.Rel)
    $obj = Join-Path $objDir ("{0:D3}_{1}.o" -f $item.Index, $base)
    $objs += $obj
    $srcUtc = (Get-Item $item.Full).LastWriteTimeUtc
    $depUtc = if (($item.Rel -like 'PortableDsc\*' -or $item.Rel -like 'iOS\*') -and $newestHeaderUtc -gt $srcUtc) { $newestHeaderUtc } else { $srcUtc }
    if ((Test-Path $obj) -and ((Get-Item $obj).LastWriteTimeUtc -ge $depUtc)) {
        continue
    }
    $flags = @('-target', 'aarch64-ios.15.0', '-O3', '-ffp-contract=fast', '-fPIC', '-w', '-DNDEBUG', '-nostdinc')
    if ($hasFfmpeg) { $flags += '-DCOMFY_IOS_HAS_FFMPEG=1' }
    if ($item.Kind -eq 'c') {
        $flags += @('-x', 'c', '-isystem', $zigInc, '-isystem', "$SdkPath\usr\include")
    } elseif ($item.Kind -eq 'cpp') {
        $flags += @('-x', 'c++', '-std=c++17', '-I', "$SdkPath\usr\include\c++\v1", '-isystem', $zigInc, '-isystem', "$SdkPath\usr\include", '-iframework', "$SdkPath\System\Library\Frameworks")
    } else {
        $flags += @('-x', 'objective-c++', '-std=c++17', '-fobjc-arc', '-I', "$SdkPath\usr\include\c++\v1", '-isystem', $zigInc, '-isystem', "$SdkPath\usr\include", '-iframework', "$SdkPath\System\Library\Frameworks")
    }
    $flags += $commonIncFlags
    $flags += @('-c', $item.Full, '-o', $obj)

    & $ZigPath cc @flags
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed ($LASTEXITCODE): $($item.Rel)"
    }
    $compiledCount++
    if (($compiledCount % 10) -eq 0 -or $compiledCount -eq $allItems.Count) {
        Write-Host "  [$compiledCount compiled] last=$($item.Rel)"
    }
}

Write-Host "Linking ProjectDiva arm64 Mach-O executable with ld64.lld..."
$binPath = Join-Path $buildRoot 'ProjectDiva'
Remove-Item $binPath -ErrorAction SilentlyContinue

$linkArgs = @(
    '-arch', 'arm64',
    '-platform_version', 'ios', '15.0.0', '16.5',
    '-syslibroot', $SdkPath,
    '-dead_strip',
    '-ObjC',
    '-F', "$SdkPath\System\Library\Frameworks",
    '-L', "$SdkPath\usr\lib"
)
$linkArgs += $objs
$linkArgs += @($vpxLib)
if ($hasFfmpeg) {
    $linkArgs += @($avformatLib, $avcodecLib)
    if (Test-Path $swresLib) { $linkArgs += @($swresLib) }
    $linkArgs += @($avutilLib)
}
$linkArgs += @(
    '-framework', 'UIKit',
    '-framework', 'Foundation',
    '-framework', 'CoreFoundation',
    '-framework', 'CoreGraphics',
    '-framework', 'OpenGLES',
    '-framework', 'QuartzCore',
    '-framework', 'AudioToolbox',
    '-framework', 'AVFoundation',
    '-framework', 'VideoToolbox',
    '-framework', 'CoreMedia',
    '-framework', 'CoreVideo',
    '-framework', 'GameController',
    '-framework', 'Security',
    '-lz',
    '-lbz2',
    '-liconv',
    '-lc++',
    '-lobjc',
    '-lSystem',
    '-o', $binPath
)

& $LldPath @linkArgs
if ($LASTEXITCODE -ne 0) {
    throw "Linking ProjectDiva failed ($LASTEXITCODE)"
}
$binBytes = [System.IO.File]::ReadAllBytes($binPath)
$magic = "{0:X2}{1:X2}{2:X2}{3:X2}" -f $binBytes[0], $binBytes[1], $binBytes[2], $binBytes[3]
if ($magic -ne 'CFFAEDFE') {
    throw "Unexpected executable magic: $magic (expected CFFAEDFE Mach-O 64-bit)"
}
Write-Host "Linked ProjectDiva Mach-O ARM64 OK: $($binBytes.Length) bytes (magic=$magic)"

# Stage Payload/ProjectDiva.app
$appDir = Join-Path $stageDir 'Payload\ProjectDiva.app'
if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
New-Item -ItemType Directory -Force -Path $appDir | Out-Null

Copy-Item $binPath (Join-Path $appDir 'ProjectDiva') -Force
[System.IO.File]::WriteAllText((Join-Path $appDir 'PkgInfo'), 'APPL????', [System.Text.Encoding]::ASCII)

# Copy DMCA-clean custom dev_rom UI assets and libvpx LICENSE
$bundledDevRom = Join-Path $repoRoot 'AndroidPort\app\src\main\apk_assets\dev_rom'
if (Test-Path $bundledDevRom) {
    $dstDevRom = Join-Path $appDir 'dev_rom'
    if (Test-Path $dstDevRom) { Remove-Item -Recurse -Force $dstDevRom }
    Copy-Item -Recurse -Force $bundledDevRom $dstDevRom
    Write-Host "Bundled dev_rom fallback from $bundledDevRom"
}
$music = Join-Path $repoRoot 'AndroidPort\app\src\main\apk_assets\music'
if (Test-Path $music) {
    $musicOut = New-Item -ItemType Directory -Force -Path (Join-Path $appDir 'music')
    Copy-Item -Force -Path (Join-Path $music '*.mp3') -Destination $musicOut.FullName
}

# Embed authentic Module Settings AET/SPR (aet_nswgam_custom.bin + slimmed spr_nswgam_custom.farc) directly into IPA bundle
$customSrcDir = $env:DIVA_CUSTOM_BUNDLE
if (-not $customSrcDir -or -not (Test-Path (Join-Path $customSrcDir 'aet_nswgam_custom.bin'))) {
    $customSrcDir = Join-Path $repoRoot 'PortableDsc\build-pc\assets\dev_rom\2d_en'
}
if ((Test-Path (Join-Path $customSrcDir 'aet_nswgam_custom.bin')) -and (Test-Path (Join-Path $customSrcDir 'spr_nswgam_custom.farc'))) {
    $customDstDir = Join-Path $appDir 'dev_rom\2d_en'
    New-Item -ItemType Directory -Force -Path $customDstDir | Out-Null
    Copy-Item (Join-Path $customSrcDir 'aet_nswgam_custom.bin') (Join-Path $customDstDir 'aet_nswgam_custom.bin') -Force
    Copy-Item (Join-Path $customSrcDir 'spr_nswgam_custom.farc') (Join-Path $customDstDir 'spr_nswgam_custom.farc') -Force
    Write-Host "Bundled aet_nswgam_custom.bin + spr_nswgam_custom.farc into IPA dev_rom/2d_en"
}
$vpxLicense = Join-Path (Split-Path $VpxInstallDir -Parent) 'src\LICENSE'
if (-not (Test-Path $vpxLicense)) { $vpxLicense = 'C:\Users\Public\ios-libvpx\src\LICENSE' }
if (Test-Path $vpxLicense) {
    Copy-Item $vpxLicense (Join-Path $appDir 'LICENSE') -Force
}

# Copy AppIcon PNGs from Assets.xcassets into app bundle root and wire CFBundleIcons in Info.plist
$iconSrc = Join-Path $repoRoot 'iOS\Assets.xcassets\AppIcon.appiconset'
$iconMap = @{
    'icon_120.png' = 'AppIcon60x60@2x.png'
    'icon_180.png' = 'AppIcon60x60@3x.png'
    'icon_152.png' = 'AppIcon76x76@2x~ipad.png'
    'icon_167.png' = 'AppIcon83.5x83.5@2x~ipad.png'
    'icon_76.png'  = 'AppIcon76x76~ipad.png'
}
foreach ($kv in $iconMap.GetEnumerator()) {
    $srcFile = Join-Path $iconSrc $kv.Key
    if (Test-Path $srcFile) {
        Copy-Item $srcFile (Join-Path $appDir $kv.Value) -Force
    }
}

# Resolve Xcode variables and inject standard iOS bundle metadata into Info.plist
$plistText = Get-Content -Raw -Encoding UTF8 (Join-Path $repoRoot 'iOS\Info.plist')
$plistText = $plistText.Replace('$(EXECUTABLE_NAME)', 'ProjectDiva')
$plistText = $plistText.Replace('$(PRODUCT_BUNDLE_IDENTIFIER)', 'org.comfy.projectdiva')
$extraPlist = @'
    <key>MinimumOSVersion</key><string>15.0</string>
    <key>CFBundleSupportedPlatforms</key><array><string>iPhoneOS</string></array>
    <key>UIDeviceFamily</key><array><integer>1</integer><integer>2</integer></array>
    <key>CFBundleIcons</key>
    <dict>
        <key>CFBundlePrimaryIcon</key>
        <dict>
            <key>CFBundleIconFiles</key>
            <array>
                <string>AppIcon60x60</string>
            </array>
        </dict>
    </dict>
    <key>CFBundleIcons~ipad</key>
    <dict>
        <key>CFBundlePrimaryIcon</key>
        <dict>
            <key>CFBundleIconFiles</key>
            <array>
                <string>AppIcon60x60</string>
                <string>AppIcon76x76</string>
                <string>AppIcon83.5x83.5</string>
            </array>
        </dict>
    </dict>
</dict></plist>
'@
$plistText = $plistText.Replace('</dict></plist>', $extraPlist)
[System.IO.File]::WriteAllText((Join-Path $appDir 'Info.plist'), $plistText, [System.Text.UTF8Encoding]::new($false))

# Keep optional user-provided asset packs out of the bundle. The bundled
# dev_rom fallback is required by GameRuntime for a self-contained launch.
if (Test-Path (Join-Path $appDir 'sfx')) { Remove-Item -Recurse -Force (Join-Path $appDir 'sfx') }

# Package IPA with proper POSIX executable permissions (0100755 on ProjectDiva) for AltStore/SideStore/TrollStore/Sideloadly
Remove-Item $OutputIpa -ErrorAction SilentlyContinue
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$fs = [System.IO.File]::Open($OutputIpa, [System.IO.FileMode]::Create)
try {
    $zip = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create, $false)
    try {
        $files = Get-ChildItem -Recurse -File $stageDir
        foreach ($f in $files) {
            $relEntry = $f.FullName.Substring($stageDir.Length + 1).Replace('\', '/')
            $entry = $zip.CreateEntry($relEntry, [System.IO.Compression.CompressionLevel]::Optimal)
            # Mark Unix creator + mode bits (0100755 for Mach-O binary, 0100644 for resources)
            $isExec = ($relEntry -eq 'Payload/ProjectDiva.app/ProjectDiva')
            $mode = if ($isExec) { 0x81ED } else { 0x81A4 }
            $entry.ExternalAttributes = ($mode -shl 16)
            $es = $entry.Open()
            try {
                $inFs = [System.IO.File]::OpenRead($f.FullName)
                try { $inFs.CopyTo($es) } finally { $inFs.Dispose() }
            } finally { $es.Dispose() }
        }
    } finally { $zip.Dispose() }
} finally { $fs.Dispose() }

$ipaInfo = Get-Item $OutputIpa
Write-Host "SUCCESS! Packaged iOS IPA: $($ipaInfo.FullName) ($($ipaInfo.Length) bytes)"
