#pragma once

#include <cmath>
#include <optional>

namespace uds {
struct PenetrationAttachments {
    float bonus{};
    bool complete{true};

    void add(std::optional<float> effect) {
        if (effect && std::isfinite(*effect)) bonus+=*effect;
        else complete=false;
    }
};

struct PenetrationDepth {
    float meters{};
    bool approximate{};

    explicit operator bool() const {
        return std::isfinite(meters) && meters>=.005f && meters<=1000.f;
    }
};

inline PenetrationDepth penetrationDepth(float baseCentimeters, float scale, float staticBonus,
    PenetrationAttachments attachments, std::optional<float> liveMeters) {
    const PenetrationDepth configured{baseCentimeters/100.f+scale*(staticBonus+attachments.bonus)-1.f,
        !attachments.complete};
    if (!attachments.complete && liveMeters) {
        const PenetrationDepth live{*liveMeters,false};
        // The inventory actor can still have the previous loadout's effects.
        if (live && (!configured || live.meters+.005f>=configured.meters)) return live;
    }
    return configured;
}
}
