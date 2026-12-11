param(
    [Parameter(Mandatory=$true)][string]$Source,
    [string]$Destination,
    [switch]$DecryptedSource
)
$ErrorActionPreference = 'Stop'
if (-not $Destination) { $Destination = Join-Path $PSScriptRoot '..\AndroidPort\app\src\main\assets\dev_rom' }
$Source = (Resolve-Path -LiteralPath $Source).Path
$Destination = [IO.Path]::GetFullPath($Destination)
if ($Destination -eq $Source -or $Destination.StartsWith($Source.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The destination must not be inside the source game directory.'
}
# CPK entry encryption (not FARC encryption). FARC/AET/SPR are left in their
# native formats for the existing ComfyLib loaders. Source files are read-only.
$aes = [Security.Cryptography.Aes]::Create()
$aes.Key = [byte[]](0xCF,0x53,0xBF,0x9C,0x37,0x67,0xAF,0xB0,0x35,0x54,0x4E,0xB9,0x96,0xAA,0x24,0x39,0x26,0x5D,0x40,0x89,0x7E,0xD0,0x1C,0x3A,0x6B,0xA6,0x5D,0xD5,0xFD,0x6C,0x19,0xA3)
$aes.IV = [byte[]](0xC2,0x55,0xFD,0x73,0xD8,0x30,0xFA,0xEF,0xD5,0x32,0x08,0x54,0xA2,0x26,0x44,0x14)
$manifest = @{}
$jobs = @{}
$script:written = 0
$backupRoot = Join-Path $PSScriptRoot ('asset-backups\mmplus-ui-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
function Import-Entry($file, $relative) {
    $bytes = [IO.File]::ReadAllBytes($file.FullName)
    $magic = [Text.Encoding]::ASCII.GetString($bytes, 0, [Math]::Min(4,$bytes.Length))
    # Legacy AET/text files have no universal magic; use -DecryptedSource for
    # exports already decrypted by another tool.
    $plain = $DecryptedSource -or $magic -in @('FARC','FArC','FArc','SPRC','AETC')
    if (-not $plain) {
        $transform = $aes.CreateDecryptor()
        try { $bytes = $transform.TransformFinalBlock($bytes,0,$bytes.Length) }
        finally { $transform.Dispose() }
    }
    if ($file.Extension -eq '.farc' -and [Text.Encoding]::ASCII.GetString($bytes,0,4) -notin @('FARC','FArC','FArc')) {
        throw "Invalid FARC after decryption: $($file.FullName)"
    }
    $target = Join-Path $Destination $relative
    $manifest[$relative] = $file.FullName.Substring($Source.Length + 1)
    if (Test-Path -LiteralPath $target) {
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            $same = [Convert]::ToBase64String($sha.ComputeHash([IO.File]::ReadAllBytes($target))) -eq
                [Convert]::ToBase64String($sha.ComputeHash($bytes))
        } finally { $sha.Dispose() }
        if ($same) { return }
        # Back up only the original destination, not intermediate overlay layers.
        $backup = Join-Path $backupRoot $relative
        if (-not (Test-Path -LiteralPath $backup)) {
            [IO.Directory]::CreateDirectory((Split-Path $backup -Parent)) | Out-Null
            [IO.File]::Copy($target,$backup,$false)
        }
    }
    [IO.Directory]::CreateDirectory((Split-Path $target -Parent)) | Out-Null
    [IO.File]::WriteAllBytes($target,$bytes)
    $script:written++
}
function Queue-Entry($file, $relative) { $jobs[$relative] = $file }
try {
    # Oldest -> newest. Never relabel Japanese PS4 assets as English.
    foreach ($pack in @('rom','rom_ps4','rom_ps4_dlc','rom_ps4_patch','rom_switch','rom_steam','rom_switch_en','rom_steam_en')) {
        $base = if ($pack -eq 'rom') { Join-Path $Source 'rom' } else { Join-Path $Source "$pack\rom" }
        $locale = if ($pack.EndsWith('_en')) { '2d_en' } else { '2d' }
        $dir = Join-Path $base '2d'
        if (Test-Path -LiteralPath $dir) {
            Get-ChildItem -LiteralPath $dir -File | Where-Object {
                $_.Name -match '^(aet|spr)_(ps4_(adv|cmn|game|menu|option|result)|nswgam_(adv|cmn|cmnbg|menu|menubg|option|songselector|game)|gam_cmn|fnt_.+|sel_pv\d+|sel_md000cmn|sel_mdr.+cmn)\.(bin|farc)$'
            } | ForEach-Object { Queue-Entry $_ "$locale\$($_.Name)" }
        }
        foreach ($name in @('gm_pv_list_tbl.farc','pv_db_switch.txt')) {
            $file = Join-Path $base $name
            if (Test-Path -LiteralPath $file) { Queue-Entry (Get-Item -LiteralPath $file) $name }
        }
    }
    # Gameplay HUD must use the PS4 Future Tone AET and its matching sprite
    # archive. Steam's gam_cmn overlay is the Mega Mix+ HUD.
    $ft2d = Join-Path $Source 'rom_ps4\rom\2d'
    foreach ($name in @('aet_gam_cmn.bin','spr_gam_cmn.farc')) {
        $file = Join-Path $ft2d $name
        if (Test-Path -LiteralPath $file) { Queue-Entry (Get-Item -LiteralPath $file) "2d\$name" }
    }
    # Resolve overlays first: each destination is decrypted/written only once,
    # making repeated imports idempotent and preserving its true original backup.
    $jobs.GetEnumerator() | Sort-Object Name | ForEach-Object { Import-Entry $_.Value $_.Name }
    $manifest.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Name)`t$($_.Value)" } |
        Set-Content -LiteralPath (Join-Path $Destination 'mmplus-ui-manifest.tsv') -Encoding UTF8
    Write-Host "Resolved $($manifest.Count) assets ($script:written written) into $Destination"
    if (Test-Path -LiteralPath $backupRoot) { Write-Host "Original destination files backed up: $backupRoot" }
} finally { $aes.Dispose() }
