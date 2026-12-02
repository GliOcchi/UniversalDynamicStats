#include <Windows.h>
#include <cwchar>
#include <SPI.h>
#include "PluginVersion.hpp"
#include "AsiModMenu.hpp"
#ifdef UDS_SHARED_SETTINGS
#include "EmbeddedMenu.hpp"
#endif
#include <atomic>

#if defined(UDS_LE2_ATTACH_DIAGNOSTIC) || defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
#include <cstdio>
#include <filesystem>
#include <fstream>
#endif

#ifdef UDS_SETTINGS_DIAGNOSTICS
#include <mutex>
void logSettingsDiagnostic(HMODULE dll,const char* message,bool first=false) noexcept {
    static std::mutex lock;
    try {
        std::lock_guard guard(lock);
        constexpr auto filename=L"DynamicStats-F11.log";
        const auto mode=first ? std::ios::trunc : std::ios::app;
        wchar_t path[32768]{};
        const auto length=GetModuleFileNameW(dll,path,ARRAYSIZE(path));
        if (length && length<ARRAYSIZE(path)) {
            std::ofstream file(std::filesystem::path(path).parent_path()/filename,mode);
            if (file) { file << message << '\n'; return; }
        }
        std::ofstream file(std::filesystem::temp_directory_path()/filename,mode);
        if (file) file << message << '\n';
    } catch (...) {}
}
#endif

#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
void logLE2Attach(const char* message,bool first=false) noexcept {
    try {
        const auto folder=std::filesystem::temp_directory_path()/"UniversalDynamicStats";
        std::filesystem::create_directories(folder);
        std::ofstream file(folder/"LE2-attach.txt",first ? std::ios::trunc : std::ios::app);
        file << message << '\n';
    } catch (...) {}
}
#endif

#ifdef UDS_LE3_DIAGNOSTICS
void logLE3Attach(HMODULE dll, const char* message, bool first) noexcept {
    try {
        const auto mode = first ? std::ios::trunc : std::ios::app;
        if (dll) {
            wchar_t path[32768]{};
            const auto length = GetModuleFileNameW(dll, path, ARRAYSIZE(path));
            if (length && length < ARRAYSIZE(path)) {
                std::ofstream file(std::filesystem::path(path).parent_path() / "LE3-attach.txt", mode);
                if (file) {
                    file << message << '\n';
                    return;
                }
            }
        }
        const auto folder = std::filesystem::temp_directory_path() / "UniversalDynamicStats";
        std::filesystem::create_directories(folder);
        std::ofstream file(folder / "LE3-attach.txt", mode);
        file << message << '\n';
    } catch (...) {}
}
#endif

#ifdef UDS_INCLUDE_LE1
namespace uds_le1 {
bool attachBackend(ISharedProxyInterface*,HMODULE);
bool detachBackend(ISharedProxyInterface*);
#ifdef UDS_SHARED_SETTINGS
bool describeSharedMenu(HMODULE, asi_menu::ProviderV1&);
const wchar_t* describeSharedOption(uint32_t index);
bool saveSharedMenu(HMODULE, unsigned, unsigned, unsigned);
#endif
}
#endif
namespace uds_le2 {
bool attachBackend(ISharedProxyInterface*,HMODULE);
bool detachBackend(ISharedProxyInterface*);
#ifdef UDS_SHARED_SETTINGS
bool describeSharedMenu(HMODULE, asi_menu::ProviderV1&);
const wchar_t* describeSharedOption(uint32_t index);
bool saveSharedMenu(HMODULE, unsigned, unsigned, unsigned);
#endif
}
namespace uds_le3 {
bool attachBackend(ISharedProxyInterface*,HMODULE);
bool detachBackend(ISharedProxyInterface*);
#ifdef UDS_SHARED_SETTINGS
bool describeSharedMenu(HMODULE, asi_menu::ProviderV1&);
const wchar_t* describeSharedOption(uint32_t index);
bool saveSharedMenu(HMODULE, unsigned, unsigned, unsigned);
#endif
}

namespace {
HMODULE module{};
bool (*detachActive)(ISharedProxyInterface*){};
#ifdef UDS_SHARED_SETTINGS
using Describe = bool (*)(HMODULE, asi_menu::ProviderV1&);
using Save = bool (*)(HMODULE, unsigned, unsigned, unsigned);
std::atomic<Describe> describeActive{};
std::atomic<asi_menu::DescribeOptionV1> describeOptionActive{};
std::atomic<Save> saveActive{};
#endif

// Check the executable name before dispatching to a game-specific backend.
bool matchesHostExecutable(SPIGameVersion host) noexcept {
    const wchar_t* expected{};
    switch (host) {
#ifdef UDS_INCLUDE_LE1
    case SPIGameVersion::LE1: expected=L"MassEffect1.exe"; break;
#endif
    case SPIGameVersion::LE2: expected=L"MassEffect2.exe"; break;
#ifndef UDS_LE2_ATTACH_DIAGNOSTIC
    case SPIGameVersion::LE3: expected=L"MassEffect3.exe"; break;
#endif
    default: return false;
    }
    wchar_t path[32768]{};
    const auto length=GetModuleFileNameW(nullptr,path,ARRAYSIZE(path));
    if (!length || length>=ARRAYSIZE(path)) return false;
    const auto* slash=std::wcsrchr(path,L'\\');
    return _wcsicmp(slash ? slash+1 : path,expected)==0;
}
}

extern "C" __declspec(dllexport) void SpiSupportDecl(wchar_t** name,wchar_t** author,wchar_t** version,int* games,int* minimum) {
    static wchar_t title[]=L"Universal Dynamic Stats", developer[]=L"Universal Dynamic Stats project";
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    static wchar_t release[]=L"" UDS_VERSION L" LE2 startup diagnostic";
    *games=SPI_GAME_LE2;
#else
#ifdef UDS_SETTINGS_DIAGNOSTICS
    static wchar_t release[]=L"" UDS_VERSION L" F11 diagnostic";
#else
    static wchar_t release[]=L"" UDS_VERSION;
#endif
    *games=SPI_GAME_LE2|SPI_GAME_LE3;
#ifdef UDS_INCLUDE_LE1
    *games|=SPI_GAME_LE1;
#endif
#endif
    *name=title; *author=developer; *version=release; *minimum=SPI_VERSION_ANY;
}
SPI_PLUGINSIDE_POSTLOAD
SPI_PLUGINSIDE_SEQATTACH
// The loader selects one backend per process.
SPI_IMPLEMENT_ATTACH {
    SPIGameVersion host{};
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    logLE2Attach("Universal Dynamic Stats " UDS_VERSION " - LE2 startup diagnostic",true);
#elif defined(UDS_LE3_DIAGNOSTICS)
    logLE3Attach(module, "Universal Dynamic Stats " UDS_VERSION " - LE3 startup diagnostic", true);
#elif defined(UDS_SETTINGS_DIAGNOSTICS)
    logSettingsDiagnostic(module,"Universal Dynamic Stats " UDS_VERSION " - F11 diagnostic",true);
#endif
    if (!InterfacePtr || detachActive) {
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
        logLE2Attach(InterfacePtr ? "ASI was already attached." : "No SPI interface was supplied.");
#elif defined(UDS_LE3_DIAGNOSTICS)
        logLE3Attach(module, InterfacePtr ? "ASI was already attached." : "No SPI interface was supplied.", false);
#endif
        return false;
    }
    const auto status=InterfacePtr->GetHostGame(&host);
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    char message[96]{};
    std::snprintf(message,sizeof(message),"SPI GetHostGame returned %d. Host game: %d.",
        static_cast<int>(status),static_cast<int>(host));
    logLE2Attach(message);
#elif defined(UDS_LE3_DIAGNOSTICS)
    unsigned long spiVersion{};
    const auto spiStatus=InterfacePtr->GetVersion(&spiVersion);
    const auto wine=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version");
    char message[160]{};
    std::snprintf(message,sizeof(message),"SPI GetHostGame returned %d. Host game: %d. SPI version: %lu (status %d). Wine: %s.",
        static_cast<int>(status),static_cast<int>(host),spiVersion,static_cast<int>(spiStatus),wine ? "detected" : "not detected");
    logLE3Attach(module, message, false);
#elif defined(UDS_SETTINGS_DIAGNOSTICS)
    unsigned long spiVersion{};
    const auto spiStatus=InterfacePtr->GetVersion(&spiVersion);
    char message[128]{};
    std::snprintf(message,sizeof(message),"SPI version=%lu (%d); GetHostGame=%d; game=%d.",
        spiVersion,static_cast<int>(spiStatus),static_cast<int>(status),static_cast<int>(host));
    logSettingsDiagnostic(module,message);
#endif
    // LEBinkProxy 2.0.0.14 can write the host while returning FailureUnsupportedYet.
    // The selected backend still verifies the PE identity and runtime boundaries.
    if (status!=SPIReturn::Success) {
        if (status!=SPIReturn::FailureUnsupportedYet || !matchesHostExecutable(host)) {
#if defined(UDS_LE2_ATTACH_DIAGNOSTIC)
            logLE2Attach("SPI host identification was rejected.");
#elif defined(UDS_LE3_DIAGNOSTICS)
            logLE3Attach(module, "SPI host identification was rejected.", false);
#elif defined(UDS_SETTINGS_DIAGNOSTICS)
            logSettingsDiagnostic(module,"SPI host identification was rejected.");
#endif
            return false;
        }
#if defined(UDS_LE2_ATTACH_DIAGNOSTIC)
        logLE2Attach("SPI returned 14 with a matching host executable. Checking the backend.");
#elif defined(UDS_LE3_DIAGNOSTICS)
        logLE3Attach(module, "SPI returned 14 with a matching host executable. Checking the backend.", false);
#endif
    }
    switch (host) {
#ifdef UDS_INCLUDE_LE1
    case SPIGameVersion::LE1:
        if (!uds_le1::attachBackend(InterfacePtr,module)) return false;
        detachActive=uds_le1::detachBackend;
#ifdef UDS_SHARED_SETTINGS
        saveActive.store(uds_le1::saveSharedMenu, std::memory_order_release);
        describeActive.store(uds_le1::describeSharedMenu, std::memory_order_release);
        describeOptionActive.store(uds_le1::describeSharedOption, std::memory_order_release);
        asi_menu::start(*InterfacePtr,module,host);
#endif
        return true;
#endif
    case SPIGameVersion::LE2:
        if (!uds_le2::attachBackend(InterfacePtr,module)) return false;
        detachActive=uds_le2::detachBackend;
#ifdef UDS_SHARED_SETTINGS
        saveActive.store(uds_le2::saveSharedMenu, std::memory_order_release);
        describeActive.store(uds_le2::describeSharedMenu, std::memory_order_release);
        describeOptionActive.store(uds_le2::describeSharedOption, std::memory_order_release);
        asi_menu::start(*InterfacePtr,module,host);
#endif
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
        logLE2Attach("LE2 attached successfully.");
#endif
        return true;
#ifndef UDS_LE2_ATTACH_DIAGNOSTIC
    case SPIGameVersion::LE3:
        if (!uds_le3::attachBackend(InterfacePtr,module)) return false;
        detachActive=uds_le3::detachBackend;
#ifdef UDS_SHARED_SETTINGS
        saveActive.store(uds_le3::saveSharedMenu, std::memory_order_release);
        describeActive.store(uds_le3::describeSharedMenu, std::memory_order_release);
        describeOptionActive.store(uds_le3::describeSharedOption, std::memory_order_release);
        asi_menu::start(*InterfacePtr,module,host);
#endif
        return true;
#endif
    default:
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
        logLE2Attach("Unsupported host. Run this diagnostic in Mass Effect 2 Legendary Edition.");
#elif defined(UDS_LE3_DIAGNOSTICS)
        logLE3Attach(module, "Unsupported host for the LE3 diagnostic.", false);
#endif
        return false;
    }
}

SPI_IMPLEMENT_DETACH {
    if (!detachActive) return true;
#ifdef UDS_SHARED_SETTINGS
    if (!asi_menu::stop()) return false;
#endif
    if (!detachActive(InterfacePtr)) return false;
    detachActive=nullptr;
#ifdef UDS_SHARED_SETTINGS
    describeActive.store(nullptr, std::memory_order_release);
    describeOptionActive.store(nullptr, std::memory_order_release);
    saveActive.store(nullptr, std::memory_order_release);
#endif
    return true;
}

BOOL WINAPI DllMain(HMODULE dll,DWORD reason,LPVOID) {
    if (reason==DLL_PROCESS_ATTACH) module=dll;
    return TRUE;
}

#ifdef UDS_SHARED_SETTINGS
extern "C" __declspec(dllexport) int AssortedAsiMenuDescribeV1(asi_menu::ProviderV1* output) noexcept {
    if (!output || output->size != sizeof(*output)) return 0;
    try {
        const auto describe = describeActive.load(std::memory_order_acquire);
        return describe && describe(module, *output);
    } catch (...) { return 0; }
}

extern "C" __declspec(dllexport) const wchar_t* AssortedAsiMenuDescribeOptionV1(uint32_t index) noexcept {
    const auto describe = describeOptionActive.load(std::memory_order_acquire);
    return describe ? describe(index) : nullptr;
}

extern "C" __declspec(dllexport) int AssortedAsiMenuSaveV1(
    uint32_t changed, uint32_t values, uint32_t hotkey) noexcept {
    try {
        const auto save = saveActive.load(std::memory_order_acquire);
        return save && save(module, changed, values, hotkey);
    } catch (...) { return 0; }
}
#endif
