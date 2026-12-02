#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace uds::le1 {
struct WeaponReadings {
    float damage, rpm, heat;
};

struct FullAutoStats {
    int coldShots;
    double burst, sustained;
};

inline bool validWeaponReadings(WeaponReadings readings, float cooling, float overheatedCooling) {
    const auto [damage,rpm,heat]=readings;
    return std::isfinite(damage) && damage>=0.f && std::isfinite(rpm) && rpm>0.f
        && std::isfinite(heat) && heat>=0.f && std::isfinite(cooling) && cooling>=0.f
        && std::isfinite(overheatedCooling) && overheatedCooling>=0.f;
}

inline std::optional<FullAutoStats> fullAutoStats(WeaponReadings readings, float cooling,
                                                float overheatedCooling, unsigned pellets) {
    if (!validWeaponReadings(readings,cooling,overheatedCooling)) return std::nullopt;
    const auto [damage,rpm,heat]=readings;
    const double interval=60.0/rpm;
    const double shotDamage=static_cast<double>(damage)*std::max(1u,pellets);
    const double burst=shotDamage/interval;
    const double netHeat=heat-cooling*interval;
    if (heat<1.f && netHeat<=0.0) return FullAutoStats{999,burst,burst};

    const double shots=heat>=1.f ? 1.0 : std::floor(1.0+(1.0-heat)/netHeat);
    const double cooldown=overheatedCooling>0.f ? std::min(10.0,1.0/overheatedCooling) : 10.0;
    const double cycle=(shots-1.0)*interval+cooldown;
    return FullAutoStats{static_cast<int>(std::min(999.0,shots)),burst,shotDamage*shots/cycle};
}

inline std::optional<FullAutoStats> burstStats(WeaponReadings readings, float cooling,
                                             float overheatedCooling, unsigned pellets,
                                             unsigned rounds, float refire) {
    if (rounds < 1 || rounds > 64 || !std::isfinite(refire) || refire < 0.f
        || !validWeaponReadings(readings,cooling,overheatedCooling)) return std::nullopt;

    const auto [damage,rpm,heat]=readings;
    const double interval=60.0/rpm;
    const double refireInterval=interval+refire;
    const double shotDamage=static_cast<double>(damage)*std::max(1u,pellets);
    const double rate=rounds/(rounds*interval+refire);
    const double netHeat=std::max(0.,heat-cooling*interval);
    const double peak=heat+(rounds-1)*netHeat;
    const double gain=peak-cooling*refireInterval;
    if (peak<1. && gain<=0.) return FullAutoStats{999,shotDamage*rate,shotDamage*rate};

    const double priorBursts=peak>=1. ? 0. : std::ceil((1.-peak)/gain);
    const double lastBurst=heat>=1.f ? 1. : std::clamp(
        1.+std::floor((1.-priorBursts*std::max(gain,0.)-heat)/netHeat),1.,static_cast<double>(rounds));
    const double shots=priorBursts*rounds+lastBurst;
    const double cooldown=overheatedCooling>0.f ? std::min(10.0,1.0/overheatedCooling) : 10.0;
    const double cycle=(shots-1.)*interval+priorBursts*refire+cooldown;
    return FullAutoStats{static_cast<int>(std::min(999.,shots)),shotDamage*rate,
        std::min(shotDamage*rate,shotDamage*shots/cycle)};
}

inline double semiautomaticBurstDps(WeaponReadings readings, unsigned pellets) {
    // Keep Comparative Weaponry's upper rating limit without flooring low RPM.
    return static_cast<double>(readings.damage)*std::max(1u,pellets)*std::min(8.,readings.rpm/60.);
}
}
