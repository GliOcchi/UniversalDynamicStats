#pragma once

#include <windows.h>
#include <SPI.h>
#include <cstdint>

namespace asi_menu {
void start(ISharedProxyInterface& spi, HMODULE module, SPIGameVersion game) noexcept;
bool stop() noexcept;
bool publishToOwner(const wchar_t* text, uint32_t length, uint32_t milliseconds) noexcept;
}
