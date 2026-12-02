# Building Universal Dynamic Stats

## Requirements

- Windows x64, Visual Studio or Build Tools with the x64 C++ toolset, and the Windows SDK with `fxc.exe`.
- PowerShell, Python 3, Java, and [JPEXS Free Flash Decompiler](https://github.com/jindrapetrik/jpexs-decompiler). Node.js runs the inventory script tests.
- A local checkout of [LExSDKv2](https://github.com/llamathings/LExSDKv2). Point `-SdkPath` at the directory containing `Src` and `External`.
- The audited Enhanced Inventory 0.4.4 `PCInventory` export. In Legendary Explorer's Package Editor, open Enhanced Inventory's `GUI_SF_EnhancedInventory.pcc` and export the full binary data of the `PCInventory` object. The build reads the GFx payload from that object export and verifies its fingerprint.

Run from the repository root with paths to those local inputs.

```powershell
./Build.ps1 -SdkPath 'C:/deps/LExSDKv2' -FfdecJar 'C:/tools/ffdec/ffdec.jar' -InventoryExport 'C:/temp/PCInventory.bin'
node Tests/LE1Preview.test.cjs
python -B Tests/test_validation.py -v
```

The build writes `DynamicStats.asi` and its default `DynamicStats.ini` to `Builds/Universal/`. It runs the native LE2 and LE3 reader tests during compilation.

## Source layout

- `Source/UniversalPlugin.cpp` dispatches the ASI loader to the selected game's backend.
- `Source/LE1Inventory/` reads Enhanced Inventory records and supplies effective stats and upgrade comparisons.
- `Source/LE2Cards.cpp` and `Source/LE3Cards.cpp` read the active equipment views and update the displayed stats.
- `Source/SettingsFile.cpp` and `Source/SharedMenuSettings.cpp` handle the INI and register the mod's F11 settings.
- `Dependencies/AsiModMenu/` contains the shared menu source snapshot used by this build. See its [module notes](Dependencies/AsiModMenu/README.md).
