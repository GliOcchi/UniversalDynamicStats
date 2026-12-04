#include "ModMenuCatalog.hpp"
#include "EmbeddedMenu.hpp"

#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <iterator>
#include <cwchar>
#include <utility>

namespace uds {
namespace {
bool describe(HMODULE module, asi_menu::ProviderV1& result) {
    const auto read = reinterpret_cast<asi_menu::DescribeProviderV1>(
        GetProcAddress(module, asi_menu::describeExport));
    if (!read || !GetProcAddress(module, asi_menu::saveExport)) return false;
    result = {};
    result.size = sizeof(result);
    if (!read(&result) || result.size != sizeof(result) || result.count == 0 ||
        result.count > asi_menu::maxToggles || result.hotkey > 12) return false;
    result.id[std::size(result.id) - 1] = 0;
    result.title[std::size(result.title) - 1] = 0;
    if (!*result.id || !*result.title) return false;
    for (unsigned index = 0; index < result.count; ++index) {
        result.labels[index][asi_menu::labelSize - 1] = 0;
        if (!*result.labels[index]) return false;
    }
    return true;
}

struct Module {
    HMODULE handle{};
    explicit Module(const wchar_t* path) { GetModuleHandleExW(0, path, &handle); }
    ~Module() { if (handle) FreeLibrary(handle); }
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
};

struct Snapshot {
    HANDLE handle = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    ~Snapshot() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
}

std::vector<MenuProvider> discoverMenuProviders(bool refreshLanguage) {
    std::vector<MenuProvider> result;
    Snapshot snapshot;
    if (snapshot.handle == INVALID_HANDLE_VALUE) return result;
    MODULEENTRY32W module{sizeof(MODULEENTRY32W)};
    if (!Module32FirstW(snapshot.handle, &module)) return result;
    do {
        const auto suffix = std::wcsrchr(module.szModule, L'.');
        if (!suffix || _wcsicmp(suffix, L".asi")) continue;
        Module current(module.szExePath);
        MenuProvider provider;
        if (current.handle && refreshLanguage) {
            const auto refresh = reinterpret_cast<void (*)()>(
                GetProcAddress(current.handle, "AssortedAsiMenuRefreshLanguageV1"));
            if (refresh) refresh();
        }
        if (!current.handle || !describe(current.handle, provider.data)) continue;
        if (std::any_of(result.begin(), result.end(), [&](const auto& other) {
            return std::wcscmp(other.data.id, provider.data.id) == 0;
        })) continue;
        const auto actions = reinterpret_cast<unsigned (*)()>(
            GetProcAddress(current.handle, "AssortedAsiMenuActionsV1"));
        if (actions) provider.actions = actions() & ((1u << provider.data.count) - 1u);
        const auto describeOption = reinterpret_cast<asi_menu::DescribeOptionV1>(
            GetProcAddress(current.handle, asi_menu::describeOptionExport));
        if (describeOption) {
            const auto copyDescription = [&](uint32_t index, std::wstring& output) {
                const auto* description = describeOption(index);
                if (description) output.assign(description, wcsnlen_s(description, asi_menu::descriptionSize - 1));
            };
            copyDescription(asi_menu::providerDescription, provider.description);
            for (unsigned index = 0; index < provider.data.count; ++index)
                copyDescription(index, provider.descriptions[index]);
        }
        provider.path = module.szExePath;
        provider.module = current.handle;
        provider.canHost = GetProcAddress(current.handle, asi_menu::captionExport) != nullptr;
        result.push_back(std::move(provider));
    } while (Module32NextW(snapshot.handle, &module));
    std::sort(result.begin(), result.end(), [](const auto& one, const auto& other) {
        if (one.data.priority != other.data.priority) return one.data.priority > other.data.priority;
        const auto title = _wcsicmp(one.data.title, other.data.title);
        return title ? title < 0 : std::wcscmp(one.data.id, other.data.id) < 0;
    });
    return result;
}

HMODULE preferredHost(const std::vector<MenuProvider>& providers) noexcept {
    const auto preferred = std::find_if(providers.begin(), providers.end(), [](const MenuProvider& page) {
        return page.canHost;
    });
    return preferred == providers.end() ? nullptr : preferred->module;
}

bool saveMenuProvider(const MenuProvider& page, unsigned changed, unsigned values, unsigned hotkey) {
    Module current(page.path.c_str());
    asi_menu::ProviderV1 state{};
    if (!current.handle || !describe(current.handle, state) ||
        std::wcscmp(page.data.id, state.id) != 0 || state.count != page.data.count) return false;
    const auto save = reinterpret_cast<asi_menu::SaveProviderV1>(
        GetProcAddress(current.handle, asi_menu::saveExport));
    const auto mask = (1u << state.count) - 1u;
    if (hotkey && !state.hotkey) return false;
    return save && save(changed & mask, values & mask, hotkey) != 0;
}
}

bool asi_menu::publishToOwner(const wchar_t* text, uint32_t length, uint32_t milliseconds) noexcept {
    // Only the elected module accepts a submission. The module reference keeps
    // the callback valid during an overlapping plugin detachment.
    try {
        for (const auto& provider : uds::discoverMenuProviders()) {
            if (!provider.canHost) continue;
            uds::Module current(provider.path.c_str());
            if (!current.handle) continue;
            const auto publish = reinterpret_cast<PublishCaptionV2>(GetProcAddress(current.handle, captionExport));
            if (publish && publish(text, length, milliseconds)) return true;
        }
    } catch (...) {}
    return false;
}
