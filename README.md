# Universal Dynamic Stats

Universal Dynamic Stats adds numerical equipment stats to the Mass Effect Legendary Edition trilogy. The same ASI selects the backend for each game. LE1 equipment stats and upgrade previews require the audited Enhanced Inventory 0.4.4 movie. The integration was developed with Elements of Comparative Weaponry 1.1. The LE1 F11 settings panel works independently of Enhanced Inventory.

[Download on Nexus Mods](https://www.nexusmods.com/masseffectlegendaryedition/mods/3632) · [Build from source](BUILDING.md)

## Features

- **LE1** adds dynamic weapon, armor, and grenade stats to Enhanced Inventory. Preview an upgrade by selecting it before installation.
- **LE2** adds numeric weapon cards and shows armor bonuses in Appearance.
- **LE3** adds numeric weapon and armor stats, detailed weapon cards, and attachment comparisons at the workbench.
- **All three games** have a clickable F11 settings menu with game-specific colors and icons.

## Install

1. Install the Bink ASI Loader for each game you want to use.
2. Close the game. If you previously installed `DynamicStatsLE1-Test.asi`, `DynamicStatsLE2.asi`, or `DynamicStatsLE3.asi`, remove the standalone ASI from the corresponding folder.
3. Copy `DynamicStats.asi` to the corresponding folder under your Mass Effect Legendary Edition installation. Copy `DynamicStats.ini` for a fresh installation. Keep your existing INI to preserve your settings when updating.

   | Game | Folder |
   | --- | --- |
   | LE1 | `Game\ME1\Binaries\Win64\ASI` |
   | LE2 | `Game\ME2\Binaries\Win64\ASI` |
   | LE3 | `Game\ME3\Binaries\Win64\ASI` |

## Settings

If you used the private build that shipped `AssortedAsiMenu.asi` separately,
update any other participating mods to their embedded-menu builds and remove
that old file from each affected game's ASI folder before launching.

Press **F11** and select **Universal Dynamic Stats** in the sidebar. The menu
lists compatible installed ASIs and accepts mouse and keyboard input during
gameplay. To change the shortcut, select **Menu settings** in the sidebar and
click **Change key**. Each game reads its own INI beside its ASI.

- In LE1, **Show extra stats** toggles the added numeric rows. The main stats still update with equipment changes. The corresponding INI setting is `[Display] ShowExtraStats`, enabled by default.
- In LE2 and LE3, RPM and damage rounding default to enabled. Both additional rate displays also default to enabled in LE2.

## Uninstall

Close the game and remove `DynamicStats.asi` from its `ASI` folder. You can also remove `DynamicStats.ini` if you no longer need your settings.

## Credits

- Universal Dynamic Stats by **GliOcchi**.
- [LExSDKv2](https://github.com/llamathings/LExSDKv2) by llamathings and contributors.
- [ME3Tweaks](https://me3tweaks.com/) for the ASI loader and modding tools.
- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut and contributors.
- [Enhanced Inventory](https://www.nexusmods.com/masseffectlegendaryedition/mods/3491) and [Elements of Comparative Weaponry](https://www.nexusmods.com/masseffectlegendaryedition/mods/639) provide the LE1 inventory and stat interfaces.

## Copyright

Copyright © 2026 GliOcchi. All rights reserved.

The source code is publicly available for reference. Except as permitted by applicable
law or GitHub's Terms of Service, obtain prior written permission from GliOcchi before
reposting or redistributing this project's original source code or binaries, or
publishing modified versions.

Third-party components remain subject to their respective licenses.
