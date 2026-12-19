#requires -Version 7.6
# SPDX-License-Identifier: GPL-3.0-or-later
# Private test subprocess. Only Test-Launcher.ps1 creates the empty portable receiver.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^test-[a-f0-9-]{36}$')][string]$RunName,
    [Parameter(Mandatory)][string]$Overlay,
    [Parameter(Mandatory)][ValidateSet('Import','Control','Select','Restart','Rollback','CheckRollback','Cache','CacheRestart')][string]$Phase,
    [ValidateSet('portable','cache-portable')][string]$ReceiverName = 'portable'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
function Require([bool]$Ok, [string]$Message) { if (!$Ok) { throw $Message } }
$repo = (Resolve-Path -LiteralPath "$PSScriptRoot/../../..").Path
$root = (Resolve-Path -LiteralPath "$repo/build/launcher/$RunName/$ReceiverName").Path
$folder = "$root\app-1.5.0"
Require ($root -eq "$repo\build\launcher\$RunName\$ReceiverName" -and
    [IO.File]::ReadAllText("$root/config.ini") -eq "UserDataFolder=$root" -and
    [IO.File]::Exists("$root/F6Launcher.exe")) 'Expected the isolated portable receiver'
$env:HYSHADE_PORTABLE_LOCAL = '1'
$env:HYSX_ROCKET_CONFIG = "$root\no-rocket-config.ini"
$env:TEMP = $env:TMP = "$root\.cache\temp"
$env:PATH = "$folder;$env:PATH"
[AppContext]::SetData('APP_CONTEXT_BASE_DIRECTORY', "$folder\")
$assembly = [Reflection.Assembly]::LoadFrom("$folder/F6Launcher.dll")
$extension = [Reflection.Assembly]::LoadFrom("$folder/HoYoShadeHub.Extensions.dll")
$cfg = $assembly.GetType('HoYoShadeHub.AppConfig',$true)
Require ($cfg::IsPortable -and $cfg::IsPortableLocal -and $cfg::AppVersion -eq '1.5.0' -and
    $cfg::UserDataFolder -eq $root -and $cfg::CacheRoot -eq "$root\cache" -and
    $cfg::CacheFolder -eq "$root\.cache" -and $cfg::ConfigPath -eq "$root\config.ini" -and
    $cfg::OptiScalerRootPath -eq "$root\OptiScaler") 'Launcher has not entered portable-local mode'
$report = [ordered]@{phase=$Phase; receiver=$ReceiverName; pid=$PID; ok=$true}
$name = 'F6-HDR-20261219'
$id = "F6/$name"
$opti = $cfg::OptiScalerRootPath
$slot = "$opti\F6\$name"
$gameKey = 'hk4e_cn'
$game = [HoYoShadeHub.Core.HoYoPlay.GameId]::FromGameBiz($gameKey)
$library = [HoYoShadeHub.Extensions.Services.OptiScalerLibrary]::new($opti)
$presets = $assembly.GetType('HoYoShadeHub.Features.OptiScaler.OptiScalerPresets',$true)
$profiles = [HoYoShadeHub.Extensions.Services.OptiScalerProfiles]
$selector = $presets::PresetKey($gameKey,$id)
$follow = $presets::FollowKey($gameKey)
$runtime = [HoYoShadeHub.Extensions.Dlls.NrRuntimeLibrary]::OptiDirectory($cfg::CacheRoot,$gameKey,$id)

function Test-ActivePayload([string]$ActiveRoot) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Overlay)
    try {
        $reader = [IO.StreamReader]::new($archive.GetEntry('filelist.json').Open())
        try { $list = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
    } finally { $archive.Dispose() }
    $hashes = [ordered]@{}
    foreach ($entry in $list.files) {
        if (!$entry.path.StartsWith("OptiScaler/$id/")) { continue }
        $leaf = $entry.path.Substring("OptiScaler/$id/".Length)
        if ($leaf -eq 'OptiScaler.ini') { continue } # Launcher adds OptiDllPath.
        $file = [IO.Path]::GetFullPath($leaf,$ActiveRoot)
        Require ($file.StartsWith("$ActiveRoot\") -and (Get-FileHash -LiteralPath $file).Hash -eq $entry.sha256) "Active payload mismatch: $leaf"
        $hashes[$leaf] = $entry.sha256
    }
    foreach ($leaf in 'F6Mod.asi','OptiScaler.dll','F6-HDR.ini') {
        Require $hashes.Contains($leaf) "Missing active file $leaf"
    }
    Require ((Test-Path -LiteralPath "$ActiveRoot/F6-HDR/reference.bin") -eq ($list.provenance.mode -eq 'internal')) 'Reference presence mismatch'
    $report.activeHashes = $hashes
    $report.activeRoot = [IO.Path]::GetRelativePath($root,$ActiveRoot)
}

function Test-Binding {
    Require ($cfg::GetSelectedOptiScalerId($game) -ceq $id -and $cfg::GetUseOptiScalerLaunchOption($game) -and
        $library.GetSelected($false).Id -ceq $id -and $cfg::IsOptiScalerBuildEnabled($id)) 'Game or global selection mismatch'
    Require ($presets::SelectedPreset($gameKey,$slot) -ceq $name) 'Incorrect preset selection'
    $expected = (Get-FileHash -LiteralPath "$opti/presets/$name.ini").Hash
    foreach ($path in "$slot/OptiScaler.ini", $profiles::ProfilePath($slot,$gameKey)) {
        if ((Get-FileHash -LiteralPath $path).Hash -ne $expected) {
            $baseText = [IO.File]::ReadAllText("$opti/presets/$name.ini").TrimEnd()
            $liveText = [IO.File]::ReadAllText($path).TrimEnd()
            $dllPath = if ($ReceiverName -eq 'portable') { $slot } else { $runtime }
            Require ($liveText -ceq ($baseText + "`r`n`r`n[Libraries]`r`nOptiDllPath = $dllPath\OptiScaler")) 'Unexpected preset change'
        }
    }
    $report.presetSha256 = $expected
    $report.build = $id
    $report.selectedPreset = $name
}

switch ($Phase) {
    'Import' {
        Require (!(Test-Path -LiteralPath $opti) -and !(Test-Path -LiteralPath $cfg::CacheRoot)) 'Receiver was not empty'
        $report.appSha256 = (Get-FileHash -LiteralPath $assembly.Location).Hash
        $report.extensionsSha256 = (Get-FileHash -LiteralPath $extension.Location).Hash
        $installer = [HoYoShadeHub.Extensions.Services.LocalPackageInstaller]::new(
            $opti, "$root/HoYoShade/reshade-shaders/Addons", "$root/Modules", $null,
            "$root/HoYoShade", $null, $cfg::CacheRoot, '1.5.0', "$root/games.json")
        $result = $installer.InstallAsync($Overlay).GetAwaiter().GetResult()
        Require ($result.Kind.ToString() -eq 'Overlay' -and !$result.GamePackReplaced) 'Wrong Launcher package type'
        $report.kind = $result.Kind.ToString()
        $zip = [IO.Compression.ZipFile]::OpenRead($Overlay)
        try {
            $reader = [IO.StreamReader]::new($zip.GetEntry('filelist.json').Open())
            try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
        } finally { $zip.Dispose() }
        foreach ($entry in $manifest.files) {
            $path = [IO.Path]::GetFullPath($entry.path,$root)
            Require ($path.StartsWith("$opti\") -and (Get-FileHash -LiteralPath $path).Hash -eq $entry.sha256) "Installed bytes differ at $($entry.path)"
        }
        $report.verifiedFiles = $manifest.files.Count
        Require ($null -eq $library.GetSelected($false) -and !$cfg::GetSelectedOptiScalerId($game)) 'Import changed selection'
    }
    { $_ -in 'Control','Select' } {
        # Call the shipping snapshot and name methods without creating an HWND.
        # The negative control isolates the reported pre-catalogue page state.
        $pageType = $assembly.GetType('HoYoShadeHub.Features.Plugins.GlobalPluginPage',$true)
        $page = [Runtime.CompilerServices.RuntimeHelpers]::GetUninitializedObject($pageType)
        $flags = [Reflection.BindingFlags]'Instance,NonPublic'
        $method = $pageType.GetMethod('ReadOptiScalerData',$flags)
        $arguments = foreach ($p in $method.GetParameters()) { ,([Activator]::CreateInstance($p.ParameterType)) }
        $snapshot = $method.Invoke($page, $arguments)
        $vm = $snapshot.Item1[0]
        Require ($vm.Id -ceq $id -and $vm.InstalledVersions.Contains($name)) 'No version in installed catalogue'
        $apply = $pageType.GetMethod('ApplySavedNames',$flags,$null,[type[]]@($vm.GetType()),$null)
        if ($Phase -eq 'Control') {
            $seen = $false
            try { $apply.Invoke($page,@($vm)) }
            catch {
                $ex = $_.Exception.GetBaseException()
                $seen = $ex -is [NullReferenceException] -and $ex.StackTrace.Contains('GlobalPluginPage.ApplySavedNames')
            }
            Require $seen 'Uninitialised catalogue did not reproduce the expected exception'
            $report.negativeControl = 'Expected NullReferenceException at ApplySavedNames with _names=null, no UI timing simulated'
            break
        }
        $store = $assembly.GetType('HoYoShadeHub.Features.Plugins.CatalogNameStore',$true)
        $pageType.GetField('_names',$flags).SetValue($page,$store::Load())
        $apply.Invoke($page,@($vm))
        $card = [Activator]::CreateInstance($assembly.GetType('HoYoShadeHub.Features.OptiScaler.OptiScalerBuildItemViewModel',$true))
        $card.SetBuilds($library.List($false),$id)
        Require ($card.BuildOptions.Contains($name) -and $card.CurrentBuildId -ceq $id -and
            $presets::List().Contains($name) -and $presets::AllowsSource($name,'F6')) 'Build or preset unavailable'
        $cfg::SetOptiScalerVersion($game,$id)
        $cfg::SetUseOptiScalerLaunchOption($game,$true)
        $library.Select($id)
        Require ($cfg::TrySetValue($selector,$name) -and $cfg::TrySetValue($follow,$name) -and
            $presets::Apply($slot,$gameKey,$name)) 'Could not apply preset'
        $report.names = 'CatalogNameStore.Load + ApplySavedNames succeeded'
        $report.option = $card.SelectedBuildOption
        Test-Binding
    }
    { $_ -in 'Restart','Cache','CacheRestart' } {
        Test-Binding
        $service = $assembly.GetType('HoYoShadeHub.Features.Plugins.GameNrRuntimeService',$true)
        $cached = $Phase -ne 'Restart'
        Require ($cached -eq ($ReceiverName -eq 'cache-portable')) 'Unexpected fixture branch'
        Require ($runtime.StartsWith("$root\cache\")) 'Runtime outside isolated receiver'
        if ($Phase -eq 'Cache') {
            # Only test the receiver's file routing. The marker is never loaded.
            $version = 'fixture-no-model'
            $store = [HoYoShadeHub.Extensions.Dlls.DllVersionStore]::new($cfg::CacheRoot)
            $nrPath = $store.DirectoryFor('dlssnr',$version)
            Require ($nrPath.StartsWith("$root\cache\")) 'Unexpected NR marker path'
            $null = [IO.Directory]::CreateDirectory($nrPath)
            [IO.File]::WriteAllText("$nrPath/nvngx_dlssnr.dll",'Inert test marker. No NR code.')
            # Start with a populated content store, like an already archived
            # NR selection. The long workspace path cannot accommodate the
            # extra 38-character staging suffix during initial NR import.
            $hash = (Get-FileHash -LiteralPath "$nrPath/nvngx_dlssnr.dll").Hash
            $canonical = "$root/cache/nr-content/$hash"
            $null = [IO.Directory]::CreateDirectory($canonical)
            [IO.File]::WriteAllText("$canonical/nvngx_dlssnr.dll",'Inert test marker. No NR code.')
            $service::SetOptiVersion($game,$version)
        }
        $service::PrepareOpti($game)
        $actual = $cfg::GetSelectedOptiScalerDll($game)
        $activeRoot = [IO.Path]::GetDirectoryName($actual)
        $wanted = if ($cached) { $runtime } else { $slot }
        Require ($actual -eq "$wanted\OptiScaler.dll" -and (Test-Path -LiteralPath $runtime) -eq $cached) 'Unexpected active root'
        $link = [HoYoShadeHub.Extensions.Services.HysxFileLink]
        if ($cached) {
            foreach ($leaf in 'F6Mod.asi','OptiScaler.dll') {
                Require ($link::AreHardLinked("$slot/$leaf","$activeRoot/$leaf")) "Not hard linked: $leaf"
            }
            Require (!$link::AreHardLinked("$slot/F6-HDR.ini","$activeRoot/F6-HDR.ini")) 'Shared HDR INI'
            Require ([IO.File]::ReadAllText("$activeRoot/nvngx_dlssnr.dll") -eq 'Inert test marker. No NR code.') 'NR binding failed'
        }
        if ($Phase -eq 'CacheRestart') {
            Require ([IO.File]::ReadAllText("$activeRoot/F6-HDR.ini").Contains('; fixture preserved')) 'Cache overwrote existing HDR configuration'
            Require (![IO.File]::ReadAllText("$slot/F6-HDR.ini").Contains('; fixture preserved')) 'Cached edit reached slot'
            $report.existingHdrPreserved = $true
            $report.activeRoot = [IO.Path]::GetRelativePath($root,$activeRoot)
            break
        }
        Require ($presets::SyncIntoProfileForLaunchChecked($activeRoot,$gameKey).Succeeded -and
            $profiles::Activate($activeRoot,$gameKey) -and $profiles::RuntimeOwner($activeRoot) -ceq $gameKey) 'Launch preparation failed'
        $mi = $assembly.GetType('HoYoShadeHub.Features.GameLauncher.F6ModSource',$true)
        $flags = [Reflection.BindingFlags]'NonPublic,Static'
        $report.miActive = $mi.GetMethod('IsActive',$flags).Invoke($null,@($game))
        $report.f6Scan = $mi.GetMethod('UsesF6Scan',$flags).Invoke($null,@($game))
        Require (!$report.miActive -and $report.f6Scan) 'Unexpected bundled MI or disabled F6 scan'
        $mi.GetMethod('Prepare',$flags).Invoke($null,@($game,$activeRoot))
        Require ([HoYoShadeHub.Extensions.Services.OptiScalerRuntime]::EnsureConfigDllPath($activeRoot)) 'Opti DLL path preparation failed'
        Test-ActivePayload $activeRoot
        $report.cache = if ($cached) { 'Independent NR marker, no model loaded' } else { 'Direct slot, no independent NR selected' }
        Require ($profiles::Store($activeRoot,$gameKey)) 'Profile storage failed'
        if ($cached) { [IO.File]::AppendAllText("$activeRoot/F6-HDR.ini",'; fixture preserved') }
        Test-Binding
    }
    'Rollback' {
        Test-Binding
        $cfg::SetUseOptiScalerLaunchOption($game,$false)
        $cfg::SetSelectedOptiScalerId($game,$null)
        $library.Select($null)
        Require ($cfg::TrySetValue($selector,'') -and $cfg::TrySetValue($follow,'')) 'Could not clear test bindings'
        $selected = $library.List($false)
        Require ($selected.Count -eq 1 -and $selected[0].Directory -eq $slot -and
            $slot.StartsWith("$root\OptiScaler\F6\")) 'Unexpected rollback target'
        Require ($library.Delete($id) -and $presets::Delete($name)) 'Launcher rollback failed'
        # 1.5.0 Delete(name) removes only the INI, leaving the source filter.
        Remove-Item -LiteralPath "$opti/presets/$name.meta.json"
    }
    'CheckRollback' {
        Require ($library.List($false).Count -eq 0 -and !$presets::List().Contains($name) -and
            !$cfg::GetSelectedOptiScalerId($game) -and !$cfg::GetUseOptiScalerLaunchOption($game) -and
            !$cfg::GetSelectedOptiScalerDll($game) -and !$presets::SelectedPreset($gameKey,$slot) -and
            !(Test-Path -LiteralPath $runtime) -and !(Test-Path -LiteralPath $slot) -and
            !(Test-Path -LiteralPath "$opti/presets/$name.meta.json")) 'Disposable receiver still has an active binding or payload'
    }
}
$report | ConvertTo-Json -Depth 4 -Compress
