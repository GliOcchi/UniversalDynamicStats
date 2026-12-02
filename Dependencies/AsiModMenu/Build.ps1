param(
    [Parameter(Mandatory)][string]$SdkPath,
    [Parameter(Mandatory)][string]$AbiPath
)
$ErrorActionPreference='Stop'
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio x64 C++ tools are required.' }
& (Join-Path $vs 'Common7/Tools/Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
$root=$PSScriptRoot
$build=(New-Item -ItemType Directory -Force "$root/Build").FullName
$sdk=(Resolve-Path -LiteralPath $SdkPath).Path
$abi=(Resolve-Path -LiteralPath $AbiPath).Path
$imgui=Join-Path $root 'Dependencies/DearImGui'
$imguiSources=@('imgui.cpp','imgui_draw.cpp','imgui_tables.cpp','imgui_widgets.cpp','backends/imgui_impl_dx11.cpp')
$imguiObjects=@('imgui.obj','imgui_draw.obj','imgui_tables.obj','imgui_widgets.obj','imgui_impl_dx11.obj')
$fxc=Join-Path $env:WindowsSdkVerBinPath 'x64/fxc.exe'
$flags=@('/nologo','/std:c++20','/EHsc','/MT','/O2','/utf-8','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN',
    "/I$build","/I$abi","/I$sdk/External","/I$sdk/Src","/I$imgui","/I$imgui/backends")
Push-Location $build
try {
    & $fxc /nologo /T vs_4_0 /E panelVertex /Vn settingsVertex /Fh InGameSettingsVertex.generated.h "$root/Source/Overlay.hlsl"
    if ($LASTEXITCODE) { throw 'Vertex shader compilation failed.' }
    & $fxc /nologo /T ps_4_0 /E panelPixel /Vn settingsPixel /Fh InGameSettingsPixel.generated.h "$root/Source/Overlay.hlsl"
    if ($LASTEXITCODE) { throw 'Pixel shader compilation failed.' }
    & cl @flags /c "$root/Source/Host.cpp" "$root/Source/ModMenuCatalog.cpp" "$root/Source/Caption.cpp"
    if ($LASTEXITCODE) { throw 'Shared menu compilation failed.' }
    & cl @flags /c @($imguiSources | ForEach-Object { Join-Path $imgui $_ })
    if ($LASTEXITCODE) { throw 'Dear ImGui compilation failed.' }
    & lib /nologo /out:EmbeddedMenu.lib Host.obj ModMenuCatalog.obj Caption.obj @imguiObjects
    if ($LASTEXITCODE) { throw 'Shared menu link failed.' }
} finally { Pop-Location }
