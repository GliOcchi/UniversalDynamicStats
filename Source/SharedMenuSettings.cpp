#include "UdsRussian.hpp"
#include "AsiModMenu.hpp"
#include "SettingsFile.hpp"

#include <windows.h>
#include <cwchar>

namespace uds {
bool saveMenuSettings(const std::filesystem::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey);

namespace {
struct Toggle { const wchar_t* label; unsigned flag; const wchar_t* description; };
#if defined(SDK_TARGET_LE1)
constexpr Toggle toggles[]{{L"Show extra stats", ShowExtraStats,
    L"Show additional equipment and upgrade stats in Enhanced Inventory."}};
#elif defined(SDK_TARGET_LE2)
constexpr Toggle toggles[]{
    {L"Round RPM", RoundRpm, L"Round displayed rounds per minute to whole numbers."},
    {L"Round damage", RoundDamage, L"Round displayed damage to whole numbers."},
    {L"Show RPM with reload", ShowReloadRpm, L"Show sustained fire rate including time spent reloading."},
    {L"Show RPM in magazine", ShowMagazineRpm, L"Show fire rate before reload time is included."}};
#else
constexpr Toggle toggles[]{
    {L"Round RPM", RoundRpm, L"Round displayed rounds per minute to whole numbers."},
    {L"Round damage", RoundDamage, L"Round displayed damage to whole numbers."}};
#endif

std::filesystem::path menuSettingsPath(HMODULE module) {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) return {};
    return std::filesystem::path(path).parent_path() / L"DynamicStats.ini";
}
}

const wchar_t* describeSharedOption(uint32_t index) {
    if (index == asi_menu::providerDescription) return uds_loc::text(L"Configure the extra weapon and equipment stats shown by UDS.");
    return index < std::size(toggles) ? uds_loc::text(toggles[index].description) : nullptr;
}

bool describeSharedMenu(HMODULE module, asi_menu::ProviderV1& result) {
    const auto path = menuSettingsPath(module);
    if (path.empty()) return false;
    const auto state = readIni(path);
    const auto settings = state ? parseSettings(*state).value_or(Settings{}) : Settings{};
    result = {};
    result.size = sizeof(result);
    result.count = static_cast<unsigned>(std::size(toggles));
    result.priority = 300;
    result.hotkey = settings.hotkey;
    wcscpy_s(result.id, L"universal-dynamic-stats");
    wcscpy_s(result.title, uds_loc::text(L"Universal Dynamic Stats"));
    for (unsigned i = 0; i < result.count; ++i) {
        wcscpy_s(result.labels[i], uds_loc::text(toggles[i].label));
        if (settings.display & toggles[i].flag) result.values |= 1u << i;
    }
    return true;
}

bool saveSharedMenu(HMODULE module, unsigned changed, unsigned values, unsigned hotkey) {
    const auto path = menuSettingsPath(module);
    if (path.empty() || (hotkey && !validSettingsHotkey(hotkey))) return false;
    const auto text = readIni(path);
    if (text && !parseSettings(*text)) return false;
    const auto current = text ? parseSettings(*text).value() : Settings{};
    auto next = current.display;
    for (unsigned i = 0; i < std::size(toggles); ++i) {
        if (!(changed & (1u << i))) continue;
        if (values & (1u << i)) next |= toggles[i].flag;
        else next &= ~toggles[i].flag;
    }
    return saveMenuSettings(path, current.display, next, current.hotkey, hotkey ? hotkey : current.hotkey);
}
}
