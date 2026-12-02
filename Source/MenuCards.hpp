#pragma once
#include "Diagnostics.hpp"
#include <array>
#include <optional>
#include <string>

namespace uds::cards {
struct Values {
    std::wstring damage, current, rate, rateInMagazine, mode, magazine, reserve, delay, interval, reloadCycle;
    std::optional<unsigned> pellets;
    std::wstring uncharged, unchargedCurrent;
    bool charged{}, fireModeOnly{}, peakRate{};
    std::wstring hipSpread, aimSpread, hipRecoil, aimRecoil;
    std::array<std::wstring,3> defenses;
    std::array<std::optional<float>,3> multipliers;
};

std::wstring number(float value,bool round=false);
std::wstring range(float low,float high,bool round=false);
std::wstring fireMode(float rounds, float delay, bool automatic);
struct FireTiming {
    std::array<float,2> rpm, capacity;
    float ammoPerShot, minRefire, burstRounds, burstDelay, quickReload, standardReload;
    bool reloadable;
    bool roundRpm{};
};
void applyFireTiming(Values& values, const FireTiming& timing);
void plasmaDamage(Values& values, float low, float high, std::optional<float> current,
    const std::array<float,3>& hitScales, std::optional<float> unchargedScale,bool round=false);
struct Layout {
    std::wstring title, top, protection, handling, lore;
    float width, column, protectionLeft, protectionColumn;
};
Layout layout(const Values& stats,float width,const std::wstring& original,
    unsigned display=ShowReloadRpm|ShowMagazineRpm);
}
