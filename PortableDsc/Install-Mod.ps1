[CmdletBinding()]
param([string[]]$Archive, [string]$Mods)
if (!$Mods) { $Mods=Join-Path $PSScriptRoot 'build-pc/mods' }
$ErrorActionPreference = 'Stop'
$tar = Join-Path $env:SystemRoot 'System32/tar.exe'
if (!$Archive) {
    Add-Type -AssemblyName System.Windows.Forms
    $picker = New-Object System.Windows.Forms.OpenFileDialog
    $picker.Filter = 'DIVA module or sound mod|*.zip;*.rar;*.7z'
    $picker.Multiselect = $true
    if ($picker.ShowDialog() -ne 'OK') { return }
    $Archive = $picker.FileNames
}
$destination = (New-Item -ItemType Directory -Force -Path $Mods).FullName
foreach ($file in $Archive) {
    $source = (Get-Item -LiteralPath $file).FullName
    $names = @(& $tar -tf $source)
    if ($LASTEXITCODE) { throw "Cannot read $source" }
    $configs = @($names | Where-Object { $_ -match '(^|/)config[.]toml$' })
    if ($configs.Count -ne 1) { throw 'Choose one mod per archive with a config.toml file.' }
    $prefix = $configs[0].Substring(0,$configs[0].Length-11)
    $name = if ($prefix) { ($prefix.TrimEnd('/') -split '/')[-1] } else { [IO.Path]::GetFileNameWithoutExtension($source) }
    if ($name -notmatch '^[^<>:"/\\|?*]+$' -or $name -match '[. ]$|^\.' -or $name -in 'rom','dev_rom','mods') { throw "Invalid mod folder $name" }
    $target = Join-Path $destination $name
    if (Test-Path -LiteralPath $target) { Write-Host "Already installed, skipped $name"; continue }
    $stage = Join-Path (Split-Path $destination -Parent) ('.diva-import-' + [guid]::NewGuid())
    [IO.Directory]::CreateDirectory($stage) | Out-Null
    try {
        $supported = $false
        foreach ($entry in $names) {
            if (!$entry.StartsWith($prefix) -or $entry.EndsWith('/')) { continue }
            $relative = $entry.Substring($prefix.Length)
            if ($relative -notmatch '^(config\.toml|rom/(?:.*\/)?[^/]+\.(?:farc|txt|bin|toml|xml))$') { continue }
            if ($entry -match '[\x00-\x1f<>:"\\|?*\[\]]|(^|/)(\.|\.\.|[^/]*[. ])(/|$)|^[-/]|//') { throw "Invalid entry $entry" }
            if ($relative -match '^rom/(?:[^/]*gm_module_tbl[^/]*|sound/(button|slide_se|slide_long))\.farc$') { $supported = $true }
            # Stream regular data to a fresh file. Never materialize archive links or run mod code.
            $out = [IO.Path]::GetFullPath((Join-Path $stage $relative))
            if (!$out.StartsWith($stage+'\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid destination' }
            [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($out)) | Out-Null
            $proc = New-Object Diagnostics.Process
            $proc.StartInfo.FileName = $tar
            $proc.StartInfo.Arguments = '-xOf "'+$source+'" -- "'+$entry+'"'
            $proc.StartInfo.UseShellExecute = $false
            $proc.StartInfo.CreateNoWindow = $true
            $proc.StartInfo.RedirectStandardOutput = $true
            $stream = [IO.File]::Open($out,[IO.FileMode]::CreateNew)
            try {
                [void]$proc.Start()
                $proc.StandardOutput.BaseStream.CopyTo($stream)
                $proc.WaitForExit()
                if ($proc.ExitCode) { throw "Extraction failed for $entry" }
            } finally { $stream.Dispose(); $proc.Dispose() }
        }
        if (!$supported) { throw 'No supported module or SFX table found.' }
        [IO.Directory]::Move($stage,$target)
        Write-Host "Installed $name. Restart the game."
    } finally {
        if ((Test-Path -LiteralPath $stage) -and (Split-Path $stage -Leaf) -match '^\.diva-import-[a-f0-9-]{36}$' -and (Split-Path $stage -Parent) -eq (Split-Path $destination -Parent)) {
            Remove-Item -LiteralPath $stage -Recurse -Force
        }
    }
}

