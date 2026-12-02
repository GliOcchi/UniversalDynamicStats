#pragma once
#include "Reader.hpp"

namespace uds {
enum class LE3MenuStatus {
    Idle, AllocatorMissing, BindFailed, WaitingForData, NoWeapon, UnresolvedWeapon,
    Loadout, Details, Store, SummaryIncomplete, DetailsTextOnly, StoreTextOnly, WeaponMods, WeaponModsIncomplete,
    Armor, ArmorIncomplete, MWMBenchFieldsMissing, MWMBenchMovieMissing, MWMLoadout
};
void bindLE3CardAllocator(const void* slot) noexcept;
LE3MenuStatus updateLE3Cards(Runtime runtime,const void* engine,bool enabled,unsigned display) noexcept;
#ifdef UDS_LE3_DIAGNOSTICS
using LE3MenuProbe=std::array<char,2048>;
void captureLE3MenuProbe(Runtime runtime,const void* engine,LE3MenuProbe& output) noexcept;
#endif
}
