#requires -Version 7.4
# SPDX-License-Identifier: GPL-3.0-or-later
# Config tests only. No project-specific runtime binaries are used.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
$folder = Join-Path $root 'build/hdr-compat-tests'
$null = New-Item -ItemType Directory -Path $folder -Force
$tool = Join-Path $PSScriptRoot 'Get-HdrCompatibility.ps1'
$map = Get-Content -LiteralPath "$PSScriptRoot/paths.example.json" -Raw | ConvertFrom-Json -AsHashtable
$map.files.OptiIni = 'OptiScaler.ini'
$map.files.HdrIni = 'F6-HDR.ini'
$map.files.sm86Ini = 'sm86.ini'
$map.files['extra.FuFuConfig'] = 'plugin.ini'
$mapPath = "$folder/paths.json"
$map | ConvertTo-Json | Set-Content -LiteralPath $mapPath
$old = "$folder/capture.json"
$opti = [IO.File]::ReadAllText("$root/configs/genshin/OptiScaler.ini")
$hdr = [IO.File]::ReadAllText("$root/configs/genshin/F6-HDR.ini")
$sm = "[FrameGeneration]`nEngine=XeSS`nMaxGeneratedFrames=3"
function Assert-HdrInventory([string]$Stage, [int]$Code, [string]$Issue='') {
    $data = & $tool -MapPath $mapPath -Stage $Stage -CompareTo $old
    if ($LASTEXITCODE -ne $Code) { throw "$Stage expected $Code got $LASTEXITCODE" }
    $report = $data | ConvertFrom-Json -AsHashtable
    if (!$report.pending.Count -or ($Issue -and ($report.violations -join ' ') -notmatch $Issue)) {
        throw "Unexpected inventory result $Issue"
    }
    if ($Stage -eq 'Capture') { $data | Set-Content -LiteralPath $old }
}
[IO.File]::WriteAllText("$folder/OptiScaler.ini", $opti)
[IO.File]::WriteAllText("$folder/F6-HDR.ini", $hdr)
[IO.File]::WriteAllText("$folder/sm86.ini", $sm)
[IO.File]::WriteAllText("$folder/plugin.ini", 'original')
Assert-HdrInventory Capture 2
Assert-HdrInventory Default 2
Assert-HdrInventory NR 1 'DlssNr.Enabled'
foreach ($case in @(
    'FrameGen.Enabled=1','FrameGen.External=0','DlssNr.Enabled=0','DlssNr.Enabled=1',
    'DlssNr.FinishedPicture=1','DlssNr.GenshinPresentPipeline=0','DlssNr.RunBeforeSR=0',
    'DlssNr.DeferredDLSS=0','FrameGen.Enabled=true ; ignored by readBool'
)) {
    $section, $key, $token = $case -split '[.=]', 3
    $bad = $opti -replace "(?ms)(^\[$section\].*?^$key\s*=)[^\r\n]*", ('${1}' + $token)
    [IO.File]::WriteAllText("$folder/OptiScaler.ini", $bad)
    $stage = if ($case -eq 'DlssNr.Enabled=1') { 'NR' } else { 'Default' }
    Assert-HdrInventory $stage 1 "$section\.$key"
    if ($case -eq 'DlssNr.Enabled=0') { Assert-HdrInventory Rollback 1 'DlssNr\.Enabled' }
}
[IO.File]::WriteAllText("$folder/OptiScaler.ini", $opti.Replace('true','TRUE').Replace('false','False'))
Assert-HdrInventory Default 2
foreach ($entry in @{
        'FGOutput'='XeFG'; 'FGInput'='NvngxFG'; 'External'='true'; 'Dx11Upscaler'='dlss'
        'FinishedPicture'='false'; 'GenshinPresentPipeline'='true'; 'DeferredDLSS'='true'
    }.GetEnumerator()) {
    $bad = $opti -replace "(?m)^$($entry.Key)\s*=.*", "$($entry.Key)=$($entry.Value)"
    [IO.File]::WriteAllText("$folder/OptiScaler.ini", $bad)
    Assert-HdrInventory Default 1 $entry.Key
}
$nr = $opti -replace '(?ms)(^\[DlssNr\].*?^Enabled\s*=\s*)false', '${1}true'
[IO.File]::WriteAllText("$folder/OptiScaler.ini", $nr)
Assert-HdrInventory NR 2
[IO.File]::WriteAllText("$folder/OptiScaler.ini", $opti)
[IO.File]::WriteAllText("$folder/F6-HDR.ini", ($hdr -replace '(?m)^Enabled\s*=.*','Enabled=true'))
Assert-HdrInventory Default 1 'F6HDR.Enabled'
[IO.File]::WriteAllText("$folder/F6-HDR.ini", ($hdr -replace '(?m)^ToneMapUINits\s*=.*','ToneMapUINits=300'))
Assert-HdrInventory Default 1 'ToneMapUINits'
[IO.File]::WriteAllText("$folder/F6-HDR.ini", $hdr)
[IO.File]::WriteAllText("$folder/sm86.ini", $sm.Replace('XeSS','Other').Replace('3','1'))
Assert-HdrInventory Default 1 'Engine.*MaxGeneratedFrames|MaxGeneratedFrames.*Engine'
[IO.File]::WriteAllText("$folder/sm86.ini", $sm)
[IO.File]::WriteAllText("$folder/plugin.ini", 'updated')
Assert-HdrInventory Default 1 'extra.FuFuConfig'
Assert-HdrInventory Rollback 1 'extra.FuFuConfig'
[IO.File]::WriteAllText("$folder/plugin.ini", 'original')
Assert-HdrInventory Rollback 2
Write-Output 'PASS Opti true/false vs HDR 1/0, stable INI, NR states, 4X, protected file drift and rollback checks. Component identity remains pending.'
exit 0
