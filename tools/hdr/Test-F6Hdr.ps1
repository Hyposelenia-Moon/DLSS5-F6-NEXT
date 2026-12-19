# SPDX-License-Identifier: GPL-3.0-or-later
# Run from VS 2022 Developer PowerShell x64. Only local testing reads reference data.
[CmdletBinding(DefaultParameterSetName='Local')]
param(
    [Parameter(ParameterSetName='Local',Mandatory)][string]$Reference,
    [Parameter(ParameterSetName='Public',Mandatory)][switch]$PublicOnly,
    [ValidateRange(0,255)][int[]]$Adapters = @(),
    [string]$Matrix
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
$src = "$repo/OptiScaler/with_dx12/tests"
$out = "$repo/build/hdr-tests"
$null = New-Item -ItemType Directory -Path $out -Force
function Invoke-Checked([string]$Program, [string[]]$Options) {
    & $Program @Options
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
if (!$PublicOnly) {
    $file = Get-Item -LiteralPath $Reference
    if ($file.Length -ne 812032 -or (Get-FileHash -LiteralPath $file.FullName).Hash -ne
        'ED918803051EA246CCA8C693EEB6BF427B72DDA974475F54504E4BEE2F9F1C23') {
        throw 'Expected the original 0.2026.1012.0135 .addon64 or identical reference.bin'
    }
    $null = New-Item -ItemType Directory -Path "$out/F6-HDR" -Force
    if ($file.FullName -ne [IO.Path]::GetFullPath("$out/F6-HDR/reference.bin")) {
        Copy-Item -LiteralPath $file.FullName -Destination "$out/F6-HDR/reference.bin" -Force
    }
}
if ($Matrix) {
    $rows = Import-Csv -LiteralPath $Matrix -Encoding utf8
    $cases = foreach ($row in $rows) {
        if ($row.case -ne 'reported_failure') { "$($row.case) $($row.changes)" }
    }
    if ($cases.Count -ne 150) { throw 'Expected an unmodified frames.csv generated with audit.py init' }
    $cases | Set-Content -LiteralPath "$out/cases.txt" -Encoding utf8NoBOM
}
Push-Location $out
try {
    Copy-Item -LiteralPath "$repo/configs/genshin/F6-HDR.ini" -Destination "$out/F6-HDR.ini" -Force
    $common = @('/nologo','/std:c++20','/O2','/EHsc','/utf-8','/W4','/WX','/fp:fast',
                "/I$repo/external/simpleini","/I$repo/OptiScaler")
    foreach ($suite in 'RenoSettingsTests','F6HdrNativeBridgeTests','RenoNativeGpuTests') {
        Invoke-Checked 'cl.exe' ($common + @("$src/$suite.cpp"))
        $exe = "$out/$suite.exe"
        if ($suite -eq 'RenoSettingsTests') {
            Invoke-Checked $exe @('F6-HDR.ini')
        } elseif ($suite -eq 'RenoNativeGpuTests' -and $PublicOnly) {
            Write-Output 'SKIP private data execution. Run again locally with -Reference.'
        } else {
            $extra = @()
            if ($Matrix -and $suite -eq 'RenoNativeGpuTests') { $extra = @('--matrix') }
            Invoke-Checked $exe (@('--warp') + $extra)
            foreach ($index in $Adapters) { Invoke-Checked $exe (@('--adapter', "$index") + $extra) }
        }
    }
} finally { Pop-Location }
