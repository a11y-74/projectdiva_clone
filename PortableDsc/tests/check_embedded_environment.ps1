$ErrorActionPreference = 'Stop'
$flags = 'PV_TRACE','PV_DISABLE_MLAA','PV_RAW_YCC','PV_RAW_SHADOW','PV_TRACE_TEXTURES','PV_TRACE_SCENE','PV_PROBE_FROM_START','PV_VALIDATE_RIG'
$old = @{}
Push-Location "$PSScriptRoot\..\build-pc"
try {
    foreach ($flag in $flags) { $old[$flag] = [Environment]::GetEnvironmentVariable($flag) }
    $env:PV_DISABLE_MLAA = $null
    $env:PV_RAW_YCC = $null
    $env:PV_RAW_SHADOW = $null
    $env:PV_TRACE = '1'
    $env:PV_TRACE_SCENE = '1'
    $env:PV_VALIDATE_RIG = '1'
    $env:PV_PROBE_FROM_START = $null
    $cases = @(
        @{ pv=32; time=2; patterns=@('IBL_SOURCE\] ns033 stage ns033.ibl','FOG\] tick=120 depth=0.4000',
            'FT_POST\] exposure=1 history=32 heads=1 bloom=4','AET\] noise_efect','MLAA\] edge area02 blend','FT_SHADOW\] esm_gauss x2 esm_filter_min esm_filter_erosion') }
        @{ pv=248; time=41; patterns=@('CUT_APPLY\] glow_pv248_c021.txt','FT_POST\] exposure=0 history=32') }
        @{ pv=248; time=39; patterns=@('CUT_APPLY\] light_pv248_c020.txt','CUT_APPLY\] glow_pv248_c020.txt',
            'CHAR_LIGHT\].*amb=0.00 0.00 0.00.*tone=0','skin_default10 active','hair_default10 active') }
        @{ pv=248; time=47; patterns=@('CUT_APPLY\] fog_pv248_c022.txt','FOG\] tick=2820 depth=0.9000') }
        @{ pv=619; time=16; patterns=@('HEAD\] actor=0 rinitm000_atam_head_00__divskn','glass_eye1 active',
            'STAGE_SKIN\] itmpv619_pic_01__divskn bones=1/1 frame=960\.00',
            'STAGE_SKIN\] itmpv619_guitar_01__divskn bones=4/4 frame=960\.00') }
        @{ pv=220; time=15; patterns=@('CLOTH_BIND\] .* CLOTH_skirt waist','CLOTH_BIND\] .* CLOTH_skirt_backface waist') }
        @{ pv=84; time=29; patterns=@('ITEM\] itmpv085_bass_01__divskn bones=4','ITEM\] itmpv085_guitar_03__divskn bones=4') }
        @{ pv=86; time=21; patterns=@('ITEM\] itmpv086_guitar_04__divskn bones=4 frame=1098\.0') }
        @{ pv=212; time=26; patterns=@('ITEM\] itmpv212_standmic_01__divskn bones=1') }
        @{ pv=724; time=54; patterns=@('IBL_SOURCE\] pv724s01 default tst.ibl','FT_POST\] exposure=1 history=32 heads=2 bloom=4',
            'FACE_MOTION\] actor=0 PV724_ECW_P1_00 frame=3240\.00',
            'FACE_MOTION\] actor=1 PV724_ECW_P2_00 frame=3240\.00','STAGE_SKIN\] stgpv724hrc_tape_orange_01__divskn bones=2/2',
            'STAGE_SKIN\] stgpv724hrc_tape_yellow_01__divskn bones=2/2') }
        @{ pv=266; time=70; patterns=@('stgpv266s01 resolved=1 count=2',
            'STAGE_DRAW\] stgpv266s01_eff_executionchamber_000 frame=4200\.00',
            'STAGE_SKIN\] stgpv266hrc_handset_01__divskn bones=102/102') }
        @{ pv=43; time=17; patterns=@('STAGE_LOOP\] stgd2pv043s01 uid=2254 stgd2pv043s01_eff_001',
            'IBL_DIR\] d2pv043s01 char=1 stage=1', 'field=6 stage=STGD2PV043S01 draws=29', 'constant000 active') }
        @{ pv=611; time=30; patterns=@('\[OSG_NORMAL\] resolved=75$', '\[RIG\] 2 1800 OK') }
        @{ pv=725; time=75; patterns=@('\[OSG_NORMAL\] resolved=24$', '\[RIG\] 1 4500 OK') }
        @{ pv=1; time=30; patterns=@('hnditm002_mic_blk_r__divskn bones=1','GRIP\] actor=0 left=1 right=1') }
        @{ pv=232; time=33; patterns=@('itmpv232_standmic_04__divskn bones=1','pv232s02.ibl','stage_blinn000 active') }
        @{ pv=710; time=31; patterns=@('pv710/chara_light.txt rows=59','char=5 stage=-1 dof=6 amount=1.00 bloom=102 cc=102') }
        @{ pv=9; time=25; patterns=@('\[WIND\] STGPV009S02','OSG_CONTACT.*-> c_tail_l_osg','62 OSAGE chains \(62 with ext_skp params\)') }
        @{ pv=9; time=45; patterns=@('slot=2 stgpv009s08_sky','stgpv009s08 resolved=1 count=2','\[AET\] yoru_bg','-> NK_YORU') }
        @{ pv=39; time=21; patterns=@('\[AET\] title_back','\[AET\] title_eff','-> TIT01','-> EFF_BALL01') }
        @{ pv=238; time=45; patterns=@('STGPV238S01_EFF_LT_001 frame=2700.00 lights=5','stgpv238s01 resolved=1',
            'c_bonbon_l_b_osg parent=kl_te_l_wj','c_bonbon_r_b_osg parent=kl_te_r_wj','\[RIG\] 2 \d+ OK') }
        @{ pv=610; time=25; patterns=@('light_pv610s01','stgpv610s01 resolved=1 count=0','draws=25','STAGE_DRAW\] stgpv610s01_eff_yippee01 frame=1500\.00',
            'STAGE_DRAW\] stgpv610s01_eff_plane_01 frame=1500\.00') }
    )
    foreach ($case in $cases) {
        $id = $case.pv
        $env:PV_TRACE_TEXTURES = if ($id -in 266,610) { '1' } else { $null }
        $path = "environment-$id.ppm"
        $log = & ./dsc-win.exe --pv3d-probe $id $case.time $path 2>&1
        if ($LASTEXITCODE -ne 0 -or !($log -match 'pv3d-probe OK') -or ($log -match 'GL error|failed|FAIL|-> missing')) {
            throw "PV $id failed with exit code $LASTEXITCODE. $($log | Select-Object -Last 4)"
        }
        foreach ($pattern in $case.patterns) {
            if (!($log -match $pattern)) { throw "PV $id missing $pattern" }
        }
        if ($id -eq 619 -and ($log -match 'HEAD\].*_sp__')) { throw 'PV 619 stacked expression meshes' }
        if ($id -in 619,220) {
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            if ([Text.Encoding]::ASCII.GetString($ppm,0,48) -notmatch '^P6\s+(\d+) (\d+)\s+255\n') { throw 'Invalid PPM' }
            $w = [int]$Matches[1]
            $h = [int]$Matches[2]
            $start = $Matches[0].Length
            # Check visible irises and the empty floor between the dancers at the reference aspect ratio.
            $box = if ($id -eq 619) { 145,53,176,83 } else { 180,135,222,171 }
            $hits = 0
            $samples = 0
            for ($y=[int]($box[1]*$h/234); $y -lt $box[3]*$h/234; $y++) {
                for ($x=[int]($box[0]*$w/416); $x -lt $box[2]*$w/416; $x++) {
                    $i = $start + 3*($x+$w*$y)
                    $red = [int]$ppm[$i]
                    if ($id -eq 619) {
                        if ($ppm[$i+2] -gt ($red+22) -and $ppm[$i+1] -gt ($red+15)) { $hits++ }
                    } elseif ($red -lt 160) { $hits++ }
                    $samples++
                }
            }
            if ($id -eq 619 -and $hits -lt $samples*.02) { throw 'PV 619 lost iris colour' }
            if ($id -eq 220 -and $hits -gt $samples*.05) { throw 'PV 220 detached cloth at world origin' }
        }
        if ($id -eq 248 -and $case.time -eq 41) {
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            if ([Text.Encoding]::ASCII.GetString($ppm,0,48) -notmatch '^P6\s+1280 720\s+255\n') { throw 'Unexpected probe format' }
            $start = $Matches[0].Length
            $clipped = 0
            $bright = 0
            for ($y=558; $y -lt 708; $y+=3) {
                for ($x=625; $x -lt 825; $x+=3) {
                    $i=$start+3*(1280*$y+$x)
                    if ($ppm[$i] -gt 180) { $bright++ }
                    if ($ppm[$i] -eq 255 -or $ppm[$i+1] -eq 255 -or $ppm[$i+2] -eq 255) { $clipped++ }
                }
            }
            if ($clipped -gt 300 -or $bright -lt 2000) { throw "PV 248 white costume clipped=$clipped bright=$bright" }
        }
        if ($id -eq 266) {
            # The unlit cell block previously collapsed to near black without a stage IBL file.
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            $lit = 0
            for ($i=64; $i -lt $ppm.Length; $i+=53) {
                if ($ppm[$i] -gt 24) { $lit++ }
            }
            if ($lit -lt $ppm.Length/53*0.1) { throw 'PV 266 lost indirect light' }
        }
        if ($id -eq 43) {
            # Check the lit face of the roof, blue cloud bank and the beam between the towers.
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            if ([Text.Encoding]::ASCII.GetString($ppm,0,48) -notmatch '^P6\s+1280 720\s+255\n') { throw 'Unexpected probe format' }
            $start = $Matches[0].Length
            foreach ($region in @(@(850,60,220,130,120,500), @(1090,466,175,85,40,1200), @(630,550,145,140,110,225))) {
                $hits = 0
                for ($y=0; $y -lt $region[3]; $y+=2) {
                    for ($x=0; $x -lt $region[2]; $x+=2) {
                        $i = $start + 3*(1280*($region[1]+$y)+$region[0]+$x)
                        if ($ppm[$i+2] -gt $region[4] -and [int]$ppm[$i+2]-[int]$ppm[$i] -gt 20) { $hits++ }
                    }
                }
                if ($hits -lt $region[5]) { throw "PV 43 lighting failed at $($region[0]),$($region[1]) with $hits samples" }
            }
        }
        if ($id -eq 232) {
            # A tree and a second singer should be visible on the two screens.
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            if ([Text.Encoding]::ASCII.GetString($ppm,0,48) -notmatch '^P6\s+(\d+) (\d+)\s+255\n') { throw 'Invalid PPM' }
            $w = [int]$Matches[1]
            $h = [int]$Matches[2]
            foreach ($left in 0.02,0.77) {
                $lit = 0
                for ($y=[int]($h*.28); $y -lt $h*.46; $y+=3) {
                    for ($x=[int]($w*$left); $x -lt $w*($left+.11); $x+=3) {
                        $i = $Matches[0].Length + 3*($x+$w*$y)
                        if ($ppm[$i+1] -gt 55) { $lit++ }
                    }
                }
                if ($lit -lt $w*$h*.0007) { throw "PV 232 dark banner at $left" }
            }
        }
        if ($id -eq 610) {
            # The torso used to saturate to pure white with CHAR ambient enabled.
            $ppm = [IO.File]::ReadAllBytes((Resolve-Path $path).Path)
            if ([Text.Encoding]::ASCII.GetString($ppm,0,48) -notmatch '^P6\s+(\d+) (\d+)\s+255\n') { throw 'Invalid PPM' }
            $w = [int]$Matches[1]
            $h = [int]$Matches[2]
            $colored = 0
            for ($y=[int]($h*.41); $y -lt $h*.56; $y++) {
                for ($x=[int]($w*.24); $x -lt $w*.295; $x++) {
                    $i = $Matches[0].Length + 3*($x+$w*$y)
                    if ([int]$ppm[$i] -gt [int]$ppm[$i+2]+25) { $colored++ }
                }
            }
            if ($colored -lt $w*$h*.001) { throw 'PV 610 lost costume colour' }
        }
        Write-Output "PV $id OK"
    }
} finally {
    foreach ($flag in $flags) { [Environment]::SetEnvironmentVariable($flag,$old[$flag]) }
    Pop-Location
}
