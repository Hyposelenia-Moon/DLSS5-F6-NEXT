# SPDX-License-Identifier: GPL-3.0-or-later
# Independent public clone only. Use a separate pwsh process.
[CmdletBinding()]
param(
    [string]$Kit,
    [string]$Toolset,
    [string]$SdkVersion = '10.0.26100.0',
    [ValidateRange(1, 8)][int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
function Get-SourceId {
    $id = git -C $root rev-parse --verify HEAD
    if ($LASTEXITCODE -or $id -cnotmatch '^[a-f0-9]{40}$') { throw 'A Git checkout is required' }
    $status = git -C $root status --porcelain=v1 --untracked-files=normal
    if ($LASTEXITCODE -or $status) { throw 'Use a clean checkout without local changes' }
    return $id
}
$commit = Get-SourceId
$locator = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'VS 2022 C++ x64 Build Tools required' }
if (!$Toolset) {
    $default = (Get-Content "$vs\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt").Trim()
    $Toolset = "$vs\VC\Tools\MSVC\$default"
}
if (!$Kit) { $Kit = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots').KitsRoot10 }
$Kit = (Resolve-Path -LiteralPath $Kit).Path.TrimEnd('\')
$vc = (Resolve-Path -LiteralPath $Toolset).Path.TrimEnd('\')
$tools = Split-Path $vc -Leaf
$msbuild = "$vs\MSBuild\Current\Bin\amd64\MSBuild.exe"
$bin = "$Kit\bin\$SdkVersion\x64"
$inc = "$Kit\Include\$SdkVersion"
$libs = "$Kit\Lib\$SdkVersion"
foreach ($file in $msbuild, "$vc\bin\Hostx64\x64\cl.exe", "$bin\rc.exe", "$libs\um\x64\d3d12.lib", "$inc\um\Windows.h") {
    if (!(Test-Path -LiteralPath $file)) { throw "Missing $file" }
}
$build = "$root\build\release"
if (Test-Path -LiteralPath $build) { throw 'build/release exists. Use a fresh checkout for each build.' }
$null = New-Item -ItemType Directory -Path "$build\out","$build\version","$build\temp","$build\generator"
$env:PATH = "$vc\bin\Hostx64\x64;$bin;$env:PATH"
$env:TEMP = $env:TMP = "$build\temp"
$env:VSLANG = '1033'
$env:INCLUDE = "$vc\include;$inc\ucrt;$inc\um;$inc\shared;$inc\winrt;$inc\cppwinrt"
$env:LIB = "$vc\lib\x64;$libs\um\x64;$libs\ucrt\x64"
$ver = "$build\version\f6_lib_build_version.h"
@(('#define VER_BUILD_DATE "{0}"' -f [DateTime]::UtcNow.ToString('yyyyMMdd_HHmmss')),
    ('#define VER_BUILD_COMMIT "{0}"' -f $commit)) | Set-Content $ver -Encoding ascii
Push-Location "$build\generator"
try {
    & cl.exe /nologo /std:c++20 /O2 /EHsc /utf-8 /W4 /WX /fp:fast "/I$root\external\simpleini" "/I$root\OptiScaler" "$root\OptiScaler\with_dx12\tests\RenoSettingsTests.cpp"
    if ($LASTEXITCODE) { throw 'Cannot compile preset generator' }
    & .\RenoSettingsTests.exe --generate "$build\out"
    if ($LASTEXITCODE) { throw 'Cannot generate HDR settings' }
    $fresh = [IO.File]::ReadAllText("$build\out\F6-HDR.ini").ReplaceLineEndings()
    if ($fresh -cne [IO.File]::ReadAllText("$root\configs\genshin\F6-HDR.ini").ReplaceLineEndings()) {
        throw 'Regenerate the checked-in template with RenoSettingsTests.exe --generate'
    }
} finally { Pop-Location }
$common = @(
    '-nologo','-noAutoResponse','-m:1','-nodeReuse:false','-p:Configuration=Release','-p:Platform=x64','-p:F6LibRelease=true',
    "-p:SolutionDir=$root\", "-p:F6VersionInclude=$build\version","-p:CL_MPCount=$Jobs", "-p:F6LinkThreads=$Jobs",
    "-p:VCToolsVersion=$tools", "-p:VCToolsInstallDir=$vc\", "-p:WindowsTargetPlatformVersion=$SdkVersion",
    "-p:WindowsSdkDir=$Kit\", "-p:UniversalCRTSdkDir=$Kit\", "-p:UCRTVersion=$SdkVersion",
    "-p:WindowsSDK_ExecutablePath_x64=$bin\", "-p:RCToolPath=$bin\", "-p:WindowsSDK_LibraryPath_x64=$libs\um\x64%3B$libs\ucrt\x64",
    "-p:WindowsSDK_IncludePath=$inc\um%3B$inc\shared%3B$inc\winrt%3B$inc\ucrt%3B$inc\cppwinrt",
    "-p:UniversalCRT_IncludePath=$inc\ucrt", "-p:UniversalCRT_LibraryPath_x64=$libs\ucrt\x64",
    "-p:CLToolPath=$vc\bin\Hostx64\x64\", "-p:LinkToolPath=$vc\bin\Hostx64\x64\",
    '-p:PreBuildEventUseInBuild=false', '-p:PreLinkEventUseInBuild=false', '-p:PostBuildEventUseInBuild=false',
    '-p:VcpkgEnabled=false','-p:LinkIncremental=false','-p:ImportDirectoryBuildProps=false','-p:ImportDirectoryBuildTargets=false'
)
foreach ($name in 'F6Mod','OptiScaler') {
    $ext = if ($name -eq 'F6Mod') {'.asi'} else {'.dll'}
    $project = if ($name -eq 'F6Mod') {"$root\OptiScaler\mods\F6Mod.vcxproj"} else {"$root\OptiScaler\OptiScaler.vcxproj"}
    # The library in external/freetype requests static LIBCMT. Resolve its CRT
    # calls against the same dynamic Release runtime used by the /MD host.
    if ($name -eq 'OptiScaler') { $env:LINK = '/NODEFAULTLIB:LIBCMT' }
    $opt = $common + @(
        "-p:IntDir=$build\$name\", "-p:OutDir=$build\out\", "-p:TargetPath=$build\out\$name$ext",
        "-p:TargetName=$name", "-p:TargetExt=$ext",'-verbosity:quiet','-fileLogger',
        "-flp:LogFile=$build\$name.log;Verbosity=normal;Encoding=UTF-8"
    )
    & $msbuild $project @opt > "$build\$name-console.txt" 2>&1
    if ($LASTEXITCODE) {
        Get-Content "$build\$name-console.txt" | Select-String -Pattern 'error|错误' | Select-Object -First 10
        throw "MSBuild failed for $name. See $build\$name.log"
    }
    Get-Content "$build\$name.log" | Select-Object -Last 5
    Get-FileHash -LiteralPath "$build\out\$name$ext"
}
if ((Get-SourceId) -cne $commit) { throw 'HEAD changed during the build' }
$files = foreach ($leaf in 'F6Mod.asi','OptiScaler.dll','F6-HDR.ini') {
    $file = Get-Item -LiteralPath "$build\out\$leaf"
    [ordered]@{name=$leaf; size=$file.Length; sha256=(Get-FileHash -LiteralPath $file.FullName).Hash.ToLowerInvariant()}
}
foreach ($pair in @{'F6Mod.asi'='F6ModGetApiV7'; 'OptiScaler.dll'='F6_NGX_D3D11_EvaluateFeatureV1'}.GetEnumerator()) {
    $exports = & dumpbin.exe /nologo /exports "$build\out\$($pair.Key)"
    if ($LASTEXITCODE -or !($exports -match "\b$($pair.Value)\b")) { throw "Missing export $($pair.Value)" }
}
[ordered]@{
    schema='F6.HDR.build/1'; commit=$commit; configuration='Release x64'
    sdk=$SdkVersion; msvc=$tools; msbuild=(Get-Item $msbuild).VersionInfo.FileVersion
    files=$files
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$build\out\build-manifest.json" -Encoding utf8NoBOM
