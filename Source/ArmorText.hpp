#pragma once
#include <string>
#include <string_view>

namespace uds {
struct ArmorDescription {
    std::wstring title, bonuses, lore;
};
ArmorDescription splitArmorDescription(std::wstring_view text);
std::wstring armorTextHtml(std::wstring_view text);
}
