#pragma once

#include "LE3Penetration.hpp"
#include <algorithm>
#include <cwchar>

namespace uds {
struct LE3AttachmentEffects {
    PenetrationAttachments penetration;
    float recoil{};
    float zoomSpread{};
    float reserve{};
    float weightRatio{};
    float extraWeight{};
    bool hasWeightEffect{};

    void markIncomplete() { penetration.complete=false; }
    bool complete() const { return penetration.complete; }

    void add(const wchar_t* name,float value) {
        if (!std::isfinite(value)) {
            markIncomplete();
            return;
        }
        // Unreal's FName comparisons ignore case.
        if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_PenetrationBonus")) penetration.add(value);
        else if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_StabilityBonus")) recoil+=value;
        else if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_AccuracyBonus")) zoomSpread-=value;
        else if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_SpareAmmoBonus")) reserve+=value;
        else if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_ExtraWeight")) {
            extraWeight+=value;
            hasWeightEffect=true;
        } else if (!_wcsicmp(name,L"SFXGameEffect_WeaponMod_WeightBonus")
            || !_wcsicmp(name,L"SFXGameEffect_WeaponMod_WeightBonus_Shared")) {
            weightRatio+=value;
            hasWeightEffect=true;
        }
    }

    float scaledValue(float ranked,float staticBonus,float live,float adjustment) const {
        if (!complete() && adjustment==0.f) return live;
        // The live actor can still carry the previous selection's effects.
        const float scaled=ranked*(staticBonus+adjustment);
        return std::isfinite(scaled) ? std::max(0.f,scaled) : scaled;
    }

    float weightValue(float ranked,float staticBonus) const {
        // Heavy attachments raise both rank endpoints before light materials scale the weight.
        return scaledValue(ranked+extraWeight,staticBonus,ranked,weightRatio);
    }
};
}
