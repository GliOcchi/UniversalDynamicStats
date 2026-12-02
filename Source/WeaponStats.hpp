#pragma once
#include "Reader.hpp"
#include <optional>

namespace uds {
struct WeaponQuantity {
    std::optional<float> configuredX, configuredY, base, resolved, staticMultiplier;
};

struct WeaponStats {
    WeaponQuantity damage, magazineCapacity, reserveCapacity, rateOfFireRpm;
    std::optional<float> nominalFireIntervalSeconds;
    std::optional<float> quickReloadSuccessSeconds, quickReloadFailureSeconds;
    std::optional<float> configuredBurstRounds, configuredBurstRefireSeconds;
};

std::optional<WeaponStats> normalizeWeaponStats(const Snapshot& snapshot) noexcept;
}
