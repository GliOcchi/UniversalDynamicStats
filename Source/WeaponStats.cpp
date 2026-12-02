#include "WeaponStats.hpp"
#include <cmath>

namespace uds {
namespace {
std::optional<float> nonNegative(float value) noexcept {
    if (std::isfinite(value) && value >= 0) return value;
    return std::nullopt;
}

std::optional<float> positive(float value) noexcept {
    if (value > 0) return nonNegative(value);
    return std::nullopt;
}

WeaponQuantity normalizeQuantity(const Scaled& source) noexcept {
    WeaponQuantity quantity;
    quantity.configuredX = nonNegative(source.x);
    quantity.configuredY = nonNegative(source.y);
    if (quantity.configuredX && quantity.configuredX == quantity.configuredY) {
        quantity.base = quantity.configuredX;
    }
    quantity.resolved = nonNegative(source.value);
    quantity.staticMultiplier = nonNegative(source.staticBonus);
    return quantity;
}
}

// Keep unavailable measurements distinct from a valid zero.
std::optional<WeaponStats> normalizeWeaponStats(const Snapshot& snapshot) noexcept {
    if (snapshot.state != State::Equipped) return std::nullopt;

    WeaponStats stats;
    stats.damage = normalizeQuantity(snapshot.damage);
    stats.magazineCapacity = normalizeQuantity(snapshot.magazine);
    stats.reserveCapacity = normalizeQuantity(snapshot.reserve);
    stats.rateOfFireRpm = normalizeQuantity(snapshot.rate);
    const auto rpm = stats.rateOfFireRpm.resolved;
    if (rpm && *rpm > 0) {
        stats.nominalFireIntervalSeconds = positive(60.0f / *rpm);
    }

    // Zero duration can mean the weapon has no conventional reload.
    stats.quickReloadSuccessSeconds = positive(snapshot.reloadSuccess);
    stats.quickReloadFailureSeconds = positive(snapshot.reloadFailure);

    const auto burstRounds = positive(snapshot.burstRounds);
    if (burstRounds && std::trunc(*burstRounds) == *burstRounds) {
        stats.configuredBurstRounds = burstRounds;
        if (*burstRounds > 1) {
            stats.configuredBurstRefireSeconds = positive(snapshot.burstRefire);
        }
    }
    return stats;
}
}
