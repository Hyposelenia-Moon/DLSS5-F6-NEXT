#requires -Version 7.6
# SPDX-License-Identifier: GPL-3.0-or-later
# Run real 1.5.0 receiver methods in fresh processes. Do not start WinUI or a game.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Portable,
    [Parameter(Mandatory)][string]$Overlay,
    [switch]$Internal
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$portableZip = (Get-Item -LiteralPath $Portable).FullName
$package = (Get-Item -LiteralPath $Overlay).FullName
$expected = '6c8b5b804839fdf7cfb1da76d17ce678b3cd2a61076932b2d806acbef59542e1'
if ((Get-FileHash -LiteralPath $portableZip).Hash -ne $expected) { throw 'Expected F6Launcher_Portable_1.5.0_x64.zip' }
[string[]]$mode = if ($Internal) { '--internal' }
python "$PSScriptRoot/overlay.py" verify $package @mode
if ($LASTEXITCODE) { throw 'Overlay verification failed' }

$repo = (Resolve-Path -LiteralPath "$PSScriptRoot/../../..").Path
function Assert-PlainDirectory([string]$Path) {
    $item = Get-Item -LiteralPath $Path -Force
    if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Expected a plain directory at $Path"
    }
}
$null = [IO.Directory]::CreateDirectory("$repo/build")
Assert-PlainDirectory "$repo/build"
$base = [IO.Directory]::CreateDirectory("$repo/build/launcher").FullName
Assert-PlainDirectory $base
$run = (New-Item -Path "$base/test-$(New-Guid)" -ItemType Directory).FullName
$summary = [ordered]@{
    launcher = '1.5.0'; portableSha256 = $expected
    overlaySha256 = (Get-FileHash -LiteralPath $package).Hash
    internal = [bool]$Internal; powershell = $PSVersionTable.PSVersion.ToString()
    test = 'Official Launcher DLLs, separate PowerShell processes, no WinUI dispatch, GPU or game'
    phases = @(); cacheFixture = @()
}
# The cache case uses a separate receiver and inert NR marker. It never
# substitutes a synthetic DLL for a file in the direct-slot rollback check.
foreach ($leaf in 'portable','cache-portable') {
    $receiver = [IO.Directory]::CreateDirectory("$run/$leaf").FullName
    $zip = [IO.Compression.ZipFile]::OpenRead($portableZip)
    try {
        foreach ($entry in $zip.Entries) {
            if ($entry.FullName -notmatch '^(F6Launcher\.exe|app-1\.5\.0/[^/\\]+\.(dll|deps\.json|runtimeconfig\.json))$') { continue }
            $destination = [IO.Path]::GetFullPath($entry.FullName, $receiver)
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination)
        }
    } finally { $zip.Dispose() }
    [IO.File]::WriteAllText("$receiver/config.ini", "UserDataFolder=$receiver")
    $null = [IO.Directory]::CreateDirectory("$receiver/HoYoShade")
    $null = [IO.Directory]::CreateDirectory("$receiver/.cache/temp")
    $phases = if ($leaf -eq 'portable') { 'Import','Control','Select','Restart','Rollback','CheckRollback' }
    else { 'Import','Select','Cache','CacheRestart' }
    foreach ($phase in $phases) {
        $result = & "$PSHOME/pwsh.exe" -NoProfile -NonInteractive -File "$PSScriptRoot/Receiver.ps1" -RunName (Split-Path -Leaf $run) -Overlay $package -Phase $phase -ReceiverName $leaf
        if ($LASTEXITCODE) { throw "Launcher $phase failed. Retained $run" }
        $record = $result | ConvertFrom-Json
        if ($record.phase -ne $phase -or !$record.ok) { throw "Unexpected result in $phase" }
        if ($leaf -eq 'portable') { $summary.phases += $record }
        else { $summary.cacheFixture += $record }
        Write-Output "PASS $leaf $phase"
    }
    # The receiver is a disposable copy created above, never a Launcher installation.
    $resolved = (Resolve-Path -LiteralPath $receiver).Path
    if ($resolved -ne "$run\$leaf" -or (Split-Path -Parent $run) -ne $base) { throw 'Unexpected test directory' }
    Assert-PlainDirectory $run
    Assert-PlainDirectory $resolved
    if (Get-ChildItem -LiteralPath $resolved -Force -Recurse -Attributes ReparsePoint) {
        throw 'Unexpected reparse point inside disposable receiver'
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
$summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$run/results.json" -Encoding utf8NoBOM
Write-Output "Results $run\results.json"
