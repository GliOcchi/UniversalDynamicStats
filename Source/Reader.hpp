#pragma once
#include <array>
#include <cstdint>

// POD copies are the only objects passed from the game thread to the writer.
namespace uds {
using Name = std::array<wchar_t, 520>;
enum class State { NoPlayer, NoWeapon, Unsupported, Invalid, Equipped };

struct Scaled {
    float x{}, y{}, value{}, staticBonus{};
    int level{}, maxLevel{};
    bool operator==(const Scaled&) const = default;
};
struct Snapshot {
    State state{State::Invalid};
    Name package{}, type{};
    int objectIndex{-1};
    Scaled damage{}, magazine{}, reserve{}, rate{};
    float recoilYaw{}, ammoPerShot{};
#ifdef SDK_TARGET_LE2
    int initialMagazines{};
    float reloadSuccess{}, reloadFailure{}, burstRounds{}, burstRefire{};
#else
    Scaled reload{};
#endif
};
struct Runtime {
    const void* objects{};
    const void* pools{};
};
Snapshot capture(Runtime runtime, const void* gameEngine) noexcept;
}

