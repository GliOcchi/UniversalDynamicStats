# ASI Mod Menu

Source snapshot of ASI Mod Menu 0.2.13, used by Universal Dynamic Stats 1.5.14.

The host discovers settings providers in the game process. The elected host owns the F11 shortcut and draws the menu in the game frame. The provider interface is declared in `Source/AsiModMenu.hpp` at the repository root.

The root build compiles the host library with the same SDK used by Universal Dynamic Stats.

`Dependencies/DearImGui/` contains the [Dear ImGui 1.92.5 snapshot](https://github.com/ocornut/imgui/tree/3912b3d9a9c1b3f17431aebafd86d2f40ee6e59c)
and its Direct3D 11 backend. See the bundled [MIT license](Dependencies/DearImGui/LICENSE.txt).
