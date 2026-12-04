#pragma once
#include "AsiModMenu.hpp"
#include <windows.h>
#include <array>
#include <string>
#include <vector>

namespace uds {
struct MenuProvider {
    asi_menu::ProviderV1 data{};
    std::wstring path;
    HMODULE module{};
    bool canHost{};
    unsigned actions{};
    std::wstring description;
    std::array<std::wstring, asi_menu::maxToggles> descriptions;
};
std::vector<MenuProvider> discoverMenuProviders(bool refreshLanguage = false);
HMODULE preferredHost(const std::vector<MenuProvider>& providers) noexcept;
bool saveMenuProvider(const MenuProvider& page, unsigned changed, unsigned values, unsigned hotkey);
}
