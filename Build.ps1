param(
    [string]$SdkPath,
    [string]$FfdecJar,
    [string]$InventoryExport,
    [switch]$LE2AttachDiagnostic,
    [switch]$LE3Diagnostics,
    [switch]$LE1InventoryTest,
    [switch]$LE1PreviewDiagnostic,
    [switch]$SettingsDiagnostic
)

$ErrorActionPreference='Stop'
if (@($LE2AttachDiagnostic,$LE3Diagnostics,$LE1InventoryTest,$LE1PreviewDiagnostic,$SettingsDiagnostic).Where({$_}).Count -gt 1) { throw 'Select one diagnostic build at a time.' }
$root=$PSScriptRoot
if (!$SdkPath) { $SdkPath=Join-Path $root 'Dependencies/LExSDKv2-main' }
if (!(Test-Path -LiteralPath (Join-Path $SdkPath 'Src/LESDK/Headers.hpp') -PathType Leaf)) {
    throw 'Provide the LExSDKv2 directory with -SdkPath.'
}
$sdk=(Resolve-Path -LiteralPath $SdkPath).Path
$embeddedMenu = !$LE2AttachDiagnostic -and !$LE3Diagnostics -and !$SettingsDiagnostic
$needsInventoryPreview=$embeddedMenu -or $LE1InventoryTest -or $LE1PreviewDiagnostic
if ($needsInventoryPreview) {
    if (!$FfdecJar -or !(Test-Path -LiteralPath $FfdecJar -PathType Leaf)) { throw 'Provide ffdec.jar with -FfdecJar.' }
    if (!$InventoryExport -or !(Test-Path -LiteralPath $InventoryExport -PathType Leaf)) { throw 'Provide the exported PCInventory object with -InventoryExport.' }
    $FfdecJar=(Resolve-Path -LiteralPath $FfdecJar).Path
    $InventoryExport=(Resolve-Path -LiteralPath $InventoryExport).Path
}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio x64 C++ tools are required.' }
& (Join-Path $vs 'Common7/Tools/Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
$buildName=if ($LE1PreviewDiagnostic) { 'LE1-Preview-Diagnostic' } elseif ($LE1InventoryTest) { 'LE1-Inventory-Test' } elseif ($LE2AttachDiagnostic) { 'LE2-Attach-Diagnostic' } elseif ($LE3Diagnostics) { 'LE3-Diagnostics' } elseif ($SettingsDiagnostic) { 'Settings-Diagnostic' } else { 'Universal' }
$build=(New-Item -ItemType Directory -Force "$root/Builds/obj/$buildName").FullName
$common=(New-Item -ItemType Directory -Force "$build/SDK/LESDK/Common").FullName

# Stage only the SDK files with global qualification or unused STL specializations.
# The generated game layouts stay untouched.
$strings=Get-Content -LiteralPath "$sdk/Src/LESDK/Common/FString.hpp" -Raw
$formatter=$strings.IndexOf('// ! std::formatter specializations')
if ($formatter -lt 0) { throw 'The SDK formatter boundary was not found.' }
Set-Content -LiteralPath "$common/FString.hpp" -Value $strings.Substring(0,$formatter) -Encoding utf8
$names=Get-Content -LiteralPath "$sdk/Src/LESDK/Common/SFXName.hpp" -Raw
$hash=$names.IndexOf('// ! std::hash specialization')
if ($hash -lt 0) { throw 'The SDK name hash boundary was not found.' }
Set-Content -LiteralPath "$common/SFXName.hpp" -Value ($names.Substring(0,$hash)+"`n#pragma pack(pop)") -Encoding utf8
foreach ($file in @('Core.hpp','Common.cpp')) {
    $source=Get-Content -LiteralPath "$sdk/Src/LESDK/Common/$file" -Raw
    Set-Content -LiteralPath "$common/$file" -Value ($source.Replace('::LESDK::','LESDK::').Replace('::Detail::','Detail::')) -Encoding utf8
}

$flags=@('/nologo','/std:c++20','/permissive','/EHsc','/MT','/O2','/utf-8','/bigobj','/Gy',
    '/DNDEBUG','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN',"/I$root/Source","/I$build/SDK","/I$sdk/Src","/I$sdk/External")
function Build-InventoryPreview($directory, [switch]$Trace) {
    $previewHeader="$directory/InventoryPreview.generated.hpp"
    $previewArgs=@($FfdecJar,"$root/Source/LE1Inventory/CompareAttachment.as",$InventoryExport,$previewHeader)
    if ($Trace) { $previewArgs+="$root/Source/LE1Inventory/TracePreview.as" }
    & python -B "$root/Source/LE1Inventory/build_preview.py" @previewArgs
    if ($LASTEXITCODE) { throw 'LE1 preview script build failed.' }
}

function Build-SettingsShaders($directory) {
    $fxc=Join-Path $env:WindowsSdkVerBinPath 'x64/fxc.exe'
    foreach ($shader in @('Vertex','Pixel')) {
        $profile=if ($shader -eq 'Vertex') { 'vs_4_0' } else { 'ps_4_0' }
        & $fxc /nologo /O3 /T $profile /E "panel$shader" /Vn "settings$shader" /Fh "$directory/InGameSettings$shader.generated.h" "$root/Source/InGameSettings.hlsl"
        if ($LASTEXITCODE) { throw "Settings $shader shader compilation failed" }
    }
}

if ($LE1InventoryTest -or $LE1PreviewDiagnostic) {
    $destination="$root/Builds/Diagnostics/LE1"
    if ($LE1PreviewDiagnostic) {
        $flags+='/DUDS_LE1_PREVIEW_DIAGNOSTIC'
        $destination+='/PreviewTrace'
    }
    Build-InventoryPreview $build -Trace:$LE1PreviewDiagnostic
    Push-Location $build
    try {
        & cl @flags "/I$build" /DSDK_TARGET_LE1 /DUDS_SDK=uds_sdk_le1 /c "$root/Source/LE1Inventory/InventoryTest.cpp" "$root/Source/TargetSDK.cpp"
        if ($LASTEXITCODE) { throw 'LE1 inventory test compilation failed.' }
        & link /nologo /dll /out:DynamicStatsLE1-Test.asi InventoryTest.obj TargetSDK.obj
        if ($LASTEXITCODE) { throw 'LE1 inventory test link failed.' }
        $dest=(New-Item -ItemType Directory -Force $destination).FullName
        Copy-Item -LiteralPath 'DynamicStatsLE1-Test.asi' -Destination $dest
    } finally { Pop-Location }
    return
}
if ($embeddedMenu) {
    $menuRoot=Join-Path $root 'Dependencies/AsiModMenu'
    $menuLibrary=Join-Path $menuRoot 'Build/EmbeddedMenu.lib'
    & (Join-Path $menuRoot 'Build.ps1') -SdkPath $sdk -AbiPath "$root/Source"
    $flags+='/DUDS_SHARED_SETTINGS',"/I$menuRoot/Source"
}
if ($LE2AttachDiagnostic) { $flags+='/DUDS_LE2_ATTACH_DIAGNOSTIC' }
if ($SettingsDiagnostic) { $flags+='/DUDS_SETTINGS_DIAGNOSTICS' }
$games=if ($LE2AttachDiagnostic) { @(2) } else { @(2,3) }
$linked=@()
if (!$LE2AttachDiagnostic -and !$LE3Diagnostics -and !$SettingsDiagnostic) {
    $backend=(New-Item -ItemType Directory -Force "$build/LE1").FullName
    Build-InventoryPreview $backend
    Build-SettingsShaders $backend
    $files=@('LE1Inventory/InventoryTest','TargetSDK','Diagnostics','SettingsFile','InGameSettings','SharedMenuSettings')
    $sources=$files | ForEach-Object { "$root/Source/$_.cpp" }
    Push-Location $backend
    try {
        & cl @flags "/I$backend" /DSDK_TARGET_LE1 /DUDS_LE1_UNIVERSAL /DUDS_SDK=uds_sdk_le1 /Duds=uds_le1 /c @sources
        if ($LASTEXITCODE) { throw 'LE1 compile failed' }
        $linked+=@($files | ForEach-Object { "$backend/$(Split-Path $_ -Leaf).obj" })
    } finally { Pop-Location }
}
foreach ($game in $games) {
    # Keep the SDK symbols for each game in their own namespace.
    $backend=(New-Item -ItemType Directory -Force "$build/LE$game").FullName
    $backendFlags=$flags
    if ($game -eq 3 -and $LE3Diagnostics) { $backendFlags+='/DUDS_LE3_DIAGNOSTICS' }
    $files=@('Reader','Diagnostics','SettingsFile','MenuCards','TargetSDK','InGameSettings','SharedMenuSettings',"LE${game}Cards")
    if ($game -eq 2) { $files+=@('WeaponStats','ArmorText') }
    $backendFlags+="/I$backend"
    Build-SettingsShaders $backend
    $sources=$files | ForEach-Object { "$root/Source/$_.cpp" }
    $objects=$files | ForEach-Object { "$backend/$_.obj" }
    $readerObjects=$objects | Where-Object { (Split-Path $_ -Leaf) -ne 'SharedMenuSettings.obj' }
    Push-Location $backend
    try {
        & cl @backendFlags "/DSDK_TARGET_LE$game" "/DUDS_SDK=uds_sdk_le$game" "/Duds=uds_le$game" /c @sources "$root/Source/Plugin.cpp" "$root/Tests/ReaderTests.cpp"
        if ($LASTEXITCODE) { throw "LE$game compile failed" }
        & link /nologo /out:ReaderTests.exe ReaderTests.obj @readerObjects user32.lib gdi32.lib d3d11.lib dxgi.lib
        if ($LASTEXITCODE) { throw "LE$game reader test link failed" }
        & ./ReaderTests.exe
        if ($LASTEXITCODE) { throw "LE$game reader tests failed" }
        $linked+=@("$backend/Plugin.obj")+@($objects)
    } finally { Pop-Location }
}

Push-Location $build
try {
    $dispatcherFlags=$flags
    if ($LE3Diagnostics) { $dispatcherFlags+='/DUDS_LE3_DIAGNOSTICS' }
    if (!$LE2AttachDiagnostic -and !$LE3Diagnostics -and !$SettingsDiagnostic) { $dispatcherFlags+='/DUDS_INCLUDE_LE1' }
    & cl @dispatcherFlags /c "$root/Source/UniversalPlugin.cpp"
    if ($LASTEXITCODE) { throw 'Universal dispatcher compile failed' }
    if ($embeddedMenu) { $linked+=$menuLibrary }
    & link /nologo /dll /out:DynamicStats.asi UniversalPlugin.obj @linked user32.lib gdi32.lib bcrypt.lib d3d11.lib dxgi.lib
    if ($LASTEXITCODE) { throw 'Universal plugin link failed' }
    $destination=if ($LE2AttachDiagnostic) { 'Diagnostics/LE2-Attach' } elseif ($LE3Diagnostics) { 'Diagnostics/LE3' } elseif ($SettingsDiagnostic) { 'Diagnostics/Settings' } else { 'Universal' }
    $dest=(New-Item -ItemType Directory -Force "$root/Builds/$destination").FullName
    Copy-Item -LiteralPath 'DynamicStats.asi' -Destination "$dest/DynamicStats.asi"
    if (!$LE2AttachDiagnostic) {
        Copy-Item -LiteralPath "$root/Source/DynamicStatsUniversal.ini" -Destination "$dest/DynamicStats.ini"
    }
} finally { Pop-Location }
