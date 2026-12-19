#requires -Version 7.4
# SPDX-License-Identifier: GPL-3.0-or-later
# Only explicitly named files are read. A matching hash does not establish actual module load.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$MapPath,
    [ValidateSet('Capture','Default','NR','Rollback')][string]$Stage = 'Capture',
    [string]$CompareTo
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$map = Get-Item -LiteralPath $MapPath
$spec = Get-Content -LiteralPath $map.FullName -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
if ($spec.schema -cne 'F6.HDR.paths/1' -or $spec.files -isnot [Collections.IDictionary]) {
    throw 'Expected F6.HDR.paths/1'
}
$modules = @('Bridge','sm86','FuFu','Opti','F6Mod','ReShade')
$roles = $modules + @('OptiIni','sm86Ini','HdrIni')
$pending = [Collections.Generic.List[string]]::new()
$violations = [Collections.Generic.List[string]]::new()
$files = [ordered]@{}
$paths = @{}
foreach ($name in $spec.files.Keys) {
    if ($name -cnotin $roles -and $name -cnotmatch '^extra\.[A-Za-z0-9_.-]+$') { throw "Unknown role $name" }
    $path = $spec.files[$name]
    if ($path -isnot [string]) { throw "Expected a file path for $name" }
    if (!$path.Trim()) { continue }
    $path = [IO.Path]::GetFullPath($path, $map.DirectoryName)
    if (![IO.File]::Exists($path)) { $pending.Add("$name 文件不可用"); continue }
    $item = Get-Item -LiteralPath $path
    $paths[$name] = $path
    if ($item.Name -in @('libxess_fg.dll','libxess.dll','libxess_dx11.dll','libxell.dll')) {
        $violations.Add("$name 指向外置 XeFG 相关库，请核实来源")
    }
    $version = if ($name -in $modules) { [Diagnostics.FileVersionInfo]::GetVersionInfo($path).FileVersion }
    $files[$name] = [ordered]@{
        file = $item.Name
        bytes = $item.Length
        sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        version = if ($version) { $version } elseif ($name -in $modules) { '待核验' } else { $null }
    }
}
foreach ($name in $roles) {
    if ($name -eq 'HdrIni' -and $Stage -in 'Capture','Rollback') { continue }
    if (!$spec.files[$name]) { $pending.Add("$name 未提供") }
}

# Read only the stable contract. Do not include user-specific paths from INI in the report.
$values = [ordered]@{}
function Read-HdrContract([string]$Role, [hashtable]$Rules) {
    if (!$paths.ContainsKey($Role)) { return }
    $section = ''
    foreach ($line in [IO.File]::ReadLines($paths[$Role], [Text.UTF8Encoding]::new($false,$true))) {
        if ($line -match '^\s*\[([^\]]+)\]') { $section = $Matches[1].Trim(); continue }
        if ($line -notmatch '^\s*([^;#=\s]+)\s*=\s*(.*)$') { continue }
        $key = "$section.$($Matches[1])"
        if (!$Rules.ContainsKey($key)) { continue }
        if ($values.Contains($key)) { $violations.Add("$key 重复"); continue }
        # SimpleIni reads through the end of the line, including trailing comments.
        $values[$key] = if ($Role -eq 'sm86Ini') { ($Matches[2] -split '[;#]', 2)[0].Trim() }
                        else { $Matches[2].Trim() }
    }
    foreach ($key in $Rules.Keys) {
        $expected = $Rules[$key]
        if (!$expected) { continue }
        if (!$values.Contains($key)) { $pending.Add("$Role 缺少 $key"); continue }
        if ($values[$key] -notin $expected) { $violations.Add("$Role $key 需要 $($expected -join '/')") }
    }
}
# Config::readBool lowercases the value and returns nullopt for numeric tokens.
# The separate [F6HDR] Enabled key uses "1" and "0" in F6HdrRuntime.h.
Read-HdrContract 'OptiIni' @{
    'Upscalers.Dx11Upscaler'='dlss_12'
    'FrameGen.Enabled'='true'; 'FrameGen.External'='false'
    'FrameGen.FGInput'='Upscaler'; 'FrameGen.FGOutput'='DLSSG'
    'DlssNr.FinishedPicture'='true'; 'DlssNr.GenshinPresentPipeline'='false'
    'DlssNr.Enabled' = switch ($Stage) { 'Default' { 'false' } 'NR' { 'true' } }
    'DlssNr.DeferredDLSS'=$null; 'DlssNr.RunBeforeSR'=$null
    'DLSSG.InterpolationCount'=$null; 'DLSSG.OverrideInterpolationCount'=$null
}
foreach ($key in 'DlssNr.DeferredDLSS','DlssNr.RunBeforeSR') {
    if ($values.Contains($key) -and $values[$key] -notin 'false','auto') {
        $violations.Add("$key 与 FinishedPicture 冲突")
    }
}
if ($Stage -in 'Capture','Rollback' -and $values.Contains('DlssNr.Enabled') -and
    $values['DlssNr.Enabled'] -notin 'true','false','auto') {
    $violations.Add('DlssNr.Enabled 需要 true/false/auto')
}
Read-HdrContract 'sm86Ini' @{ 'FrameGeneration.Engine'='XeSS'; 'FrameGeneration.MaxGeneratedFrames'='3'; 'General.Enabled'=$null }
if ($values.Contains('General.Enabled') -and $values['General.Enabled'] -ne '1') {
    $violations.Add('sm86 General.Enabled 需要 1')
}
if ($Stage -eq 'Default') {
    Read-HdrContract 'HdrIni' @{
        'F6HDR.Enabled'='1'; 'F6HDR.Preset'='1'
        'genshin-native-lut-hdr-v4.SettingsMode'='2'; 'genshin-native-lut-hdr-v4.uiLanguage'='zh-CN'
        'genshin-native-lut-hdr-v4-preset1.ToneMapUINits'='400'
    }
}

$changes = [ordered]@{}
if ($Stage -ne 'Capture') {
    if (!$CompareTo) { $pending.Add('未提供更新前的原机清单') }
    else {
        $old = Get-Content -LiteralPath $CompareTo -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
        if ($old.schema -cne 'F6.HDR.inventory/1' -or $old.stage -ne 'Capture') { throw 'Expected Capture inventory' }
        if ($old.pending.Count -or $old.violations.Count) { $pending.Add('原机清单尚未核验') }
        foreach ($name in ($old.files.Keys + $files.Keys | Sort-Object -Unique)) {
            $before = if ($old.files[$name]) { $old.files[$name].sha256 }
            $after = if ($files[$name]) { $files[$name].sha256 }
            if ($before -eq $after) { continue }
            $changes[$name] = @{before=$before; after=$after}
            if ($Stage -eq 'Rollback' -or $name -notin 'Opti','F6Mod','OptiIni','HdrIni') {
                $violations.Add("$name 与更新前哈希不一致")
            }
        }
        foreach ($key in 'DLSSG.InterpolationCount','DLSSG.OverrideInterpolationCount') {
            if ($old.values[$key] -ne $values[$key]) { $violations.Add("$key 与更新前不同") }
        }
    }
}
$result = [ordered]@{
    schema='F6.HDR.inventory/1'; stage=$Stage; utc=[DateTime]::UtcNow.ToString('o')
    files=$files; values=$values; changes=$changes; pending=$pending; violations=$violations
    static = if ($violations.Count) { '不一致' } elseif ($pending.Count) { '待核验' } else { '已核对指定文件和字段' }
    runtime = '待核验。实际版本、加载顺序、4X、NR/HDR、画面与性能需真机日志和现场复核。'
}
$result | ConvertTo-Json -Depth 6
if ($violations.Count) { exit 1 }
if ($pending.Count) { exit 2 }
exit 0
