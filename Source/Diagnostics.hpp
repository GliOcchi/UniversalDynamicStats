#pragma once
#include "Reader.hpp"
#include <optional>
#include <string>
#include <string_view>

namespace uds {
enum DisplayFlag : unsigned { RoundRpm=4, RoundDamage=8, ShowReloadRpm=16, ShowMagazineRpm=32, ShowExtraStats=64 };
inline constexpr unsigned displayMask=RoundRpm|RoundDamage|ShowReloadRpm|ShowMagazineRpm;
inline constexpr unsigned defaultDisplay=RoundRpm|ShowReloadRpm|ShowMagazineRpm
#ifdef SDK_TARGET_LE1
    |ShowExtraStats
#endif
    ;
inline constexpr unsigned defaultSettingsHotkey=11;
constexpr bool validSettingsHotkey(unsigned key) { return key>=1 && key<=12; }
struct Settings {
    bool enabled{true};
    bool automatic{true};
    unsigned display{defaultDisplay};
    unsigned hotkey{defaultSettingsHotkey};
};
std::optional<Settings> parseSettings(std::string_view);
std::string updateDisplayIni(std::string_view text,unsigned display,unsigned changed,
    std::optional<unsigned> hotkey=std::nullopt);
std::string snapshotJson(const Snapshot&);
}
