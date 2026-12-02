#include "EngineView.hpp"
#include <cwchar>

namespace uds {
namespace {
static_assert(offsetof(UObject, Class) == 0x50);
static_assert(offsetof(FScaledFloat, Value) == 0x20);
static_assert(sizeof(FScaledFloat) == 0x28);
Scaled readScaled(const FScaledFloat& s) {
    return {s.X, s.Y, s.Value, s.StaticBonus, s.Level, s.MaxLevel};
}

// Follow the local player to the equipped weapon, checking each object before use.
void inspect(Runtime runtime, const UGameEngine* engine, Snapshot& out) {
    if (!runtime.objects || !runtime.pools || !engine) return;
    View v{*static_cast<const TArray<UObject*>*>(runtime.objects),
           static_cast<const SFXNameEntry* const*>(runtime.pools)};
    if (!v.objects.GetData() || v.objects.Count() > v.objects.Capacity()
        || !v.is(engine, L"Engine", L"GameEngine", offsetof(UEngine, GamePlayers)+sizeof(engine->GamePlayers))) return;
    const auto& players = engine->GamePlayers;
    if (players.Count() == 0) { out.state = State::NoPlayer; return; }
    if (players.Count() > players.Capacity() || players.Count() > 16 || !players.GetData()) return;
    const auto* local = players.GetData()[0];
    if (!local) { out.state = State::NoPlayer; return; }
    if (!v.is(local, L"Engine", L"LocalPlayer", offsetof(UPlayer, Actor)+sizeof(void*))) return;
    const auto* pc = local->Actor;
    if (!pc) { out.state = State::NoPlayer; return; }
    if (!v.is(pc, L"Engine", L"PlayerController", offsetof(AController, Pawn)+sizeof(void*))) return;
    const auto* pawn = pc->Pawn;
    if (!pawn) { out.state = State::NoPlayer; return; }
    if (!v.is(pawn, L"Engine", L"Pawn", offsetof(APawn, Weapon)+sizeof(void*))) return;
    const auto* weapon = pawn->Weapon;
    if (!weapon) { out.state = State::NoWeapon; return; }
    if (!v.live(weapon) || !v.live(weapon->Class) || !v.name(weapon->Class, out.type)
        || !v.name(weapon->Class->Outer, out.package)) return;
    if (!v.is(weapon, L"SFXGame", L"SFXWeapon", offsetof(ASFXWeapon, RecoilYawScale)+sizeof(float))) {
        out.state = State::Unsupported;
        return;
    }
    const auto* w = static_cast<const ASFXWeapon*>(weapon);
    out.objectIndex = w->ObjectInternalInteger;
    out.damage = readScaled(w->Damage);
    out.magazine = readScaled(w->MagSize);
    out.reserve = readScaled(w->MaxSpareAmmo);
    out.rate = readScaled(w->RateOfFire);
    out.recoilYaw = w->RecoilYawScale;
    out.ammoPerShot = w->AmmoPerShot;
#ifdef SDK_TARGET_LE2
    out.initialMagazines = w->InitialMagazines;
    out.reloadSuccess = w->ReloadSuccessDuration;
    out.reloadFailure = w->ReloadFailureDuration;
    out.burstRounds = w->BurstRounds;
    out.burstRefire = w->BurstRefireTime;
#else
    out.reload = readScaled(w->ReloadDuration);
#endif
    out.state = State::Equipped;
}
}

// A stale object can disappear during a level or equipment transition.
Snapshot capture(Runtime runtime, const void* gameEngine) noexcept {
    Snapshot out{};
    __try { inspect(runtime, static_cast<const UGameEngine*>(gameEngine), out); }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return {};
    }
    return out;
}
}
