#pragma once
#include "Reader.hpp"
namespace UDS_SDK { class UBioSFPanel; }

namespace uds {
bool menuMovieReady(const UDS_SDK::UBioSFPanel& panel) noexcept;
// Only the game thread may call this after the engine tick.
void updateCards(Runtime runtime,const void* engine,bool enabled,unsigned display) noexcept;
void bindMenuAllocator(const void* allocatorSlot) noexcept;
}
