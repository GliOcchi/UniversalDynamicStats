#include "Diagnostics.hpp"
#include "SettingsFile.hpp"
#include "PluginVersion.hpp"
#include "InGameSettings.hpp"
#ifdef SDK_TARGET_LE2
#include "LE2Cards.hpp"
#else
#include "LE3Cards.hpp"
#endif
#include <windows.h>
#include <bcrypt.h>
#include <SPI.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <cstring>
#include <iterator>

#if defined(UDS_LE2_ATTACH_DIAGNOSTIC) || defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
#include <cstdio>
#endif
#ifdef UDS_SETTINGS_DIAGNOSTICS
void logSettingsDiagnostic(HMODULE,const char*,bool first=false) noexcept;
#endif
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
void logLE2Attach(const char*,bool first=false) noexcept;
#endif
#ifdef UDS_LE3_DIAGNOSTICS
void logLE3Attach(HMODULE, const char*, bool first=false) noexcept;
#endif

namespace {
namespace fs = std::filesystem;
struct ExecutableVariant {
    DWORD imageSize;
    std::streamoff fileSize;
    const char* sha256;
    DWORD objects, names, allocator, tickEnd, tickUnwind;
};
#ifdef SDK_TARGET_LE2
constexpr int game = 2;
constexpr DWORD stamp = 0x60aeefa5, imageSize = 0x1d6a000, tickRva = 0x546980;
char namesSignature[] = "4C 8D 25 ?? ?? ?? ?? 33 F6 49 8B E9";
char objectsSignature[] = "48 8B 05 ?? ?? ?? ?? 4D 8B 0C ?? 4D 85 C9";
constexpr ExecutableVariant alternate{0x1d69000,25452032,
    "809CE91722048970A5865186C8CE6F872339F1383C7CEAE4573112D50A169251",
    0x173cc48,0x1668a10,0x1682378,0x5477ea,0x14e999c};
#else
constexpr int game = 3;
constexpr DWORD stamp = 0x60aef0c4, imageSize = 0x1ed2000, tickRva = 0x5502c0;
char namesSignature[] = "4C 8D 0D ?? ?? ?? ?? 66 66 0F 1F 84 ?? 00 00 00 00 48 8B 16";
char objectsSignature[] = "48 8B 0D ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 4C 8B 43";
constexpr ExecutableVariant alternate{0x1ed1000,26887680,
    "B453871EB6EACFF0C646490FFBC588F743399A829B1F9E31CD7775DC95DA8001",
    0x1887e40,0x17b33d0,0x17cd588,0x55116f,0x1617b8c};
#endif
constexpr BYTE alternateTickEntry[]={0x48,0x8b,0xc4,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
    0x48,0x8d,0xa8,0xa8,0xfc,0xff,0xff,0x48,0x81,0xec,0x20,0x04,0x00,0x00};
constexpr char hookName[] = "UniversalDynamicStats.EquippedWeaponTick";
constexpr unsigned hotkeyShift=8;
#ifdef UDS_LE3_DIAGNOSTICS
struct Sample { uds::Snapshot snapshot; bool manual{}; ULONGLONG tick{}; uds::LE3MenuProbe menuProbe{}; };
std::array<Sample,16> queue;
std::atomic<unsigned> head{}, tail{}, dropped{};
std::atomic<uds::LE3MenuStatus> menuStatus{};
#endif
std::atomic<unsigned> options{uds::defaultSettingsHotkey<<hotkeyShift};
uds::Runtime runtime;
using Tick = void(*)(void*, float);
void* original{};
HANDLE stopEvent{}, worker{};
HMODULE module{};
bool installed{};
std::atomic<bool> ready{};
ISharedProxyInterface* backendSPI{};
HANDLE settingsRequestEvent{};
unsigned settingsFunctionKey(unsigned flags) {
    const auto key=flags>>hotkeyShift;
    return key ? key : uds::defaultSettingsHotkey;
}
unsigned settingsVirtualKey(unsigned flags) { return VK_F1+settingsFunctionKey(flags)-1; }

void tick(void* engine, float delta) {
    reinterpret_cast<Tick>(original)(engine,delta);
    const unsigned flags = options.load(std::memory_order_relaxed);
#ifndef UDS_SHARED_SETTINGS
    static bool lastSettingsKey{};
    static unsigned lastBinding=uds::defaultSettingsHotkey;
    const auto binding=settingsFunctionKey(flags);
    const bool settingsKey=(GetAsyncKeyState(settingsVirtualKey(flags)) & 0x8000)!=0;
    if (settingsKey && !lastSettingsKey && binding==lastBinding) {
        HWND foreground=GetForegroundWindow();
        DWORD ownerPid{};
        GetWindowThreadProcessId(foreground,&ownerPid);
        const bool accepted=ownerPid==GetCurrentProcessId() && GetAncestor(foreground,GA_ROOTOWNER)==foreground;
#ifdef UDS_SETTINGS_DIAGNOSTICS
        logSettingsDiagnostic(module,accepted ? "Shortcut detected and accepted." :
            ownerPid==GetCurrentProcessId() ? "Shortcut rejected: foreground window has an owner." :
            "Shortcut rejected: game was not the foreground process.");
#endif
        if (accepted) {
            uds::requestInGameSettings(foreground);
            SetEvent(settingsRequestEvent);
        }
    }
    lastSettingsKey=settingsKey;
    lastBinding=binding;
#endif
#ifdef SDK_TARGET_LE2
    uds::updateCards(runtime,engine,(flags & 1)!=0,flags & uds::displayMask);
#elif defined(UDS_LE3_DIAGNOSTICS)
    const auto status=uds::updateLE3Cards(runtime,engine,(flags & 1)!=0,flags & uds::displayMask);
    if (status!=menuStatus.load(std::memory_order_relaxed)) menuStatus.store(status,std::memory_order_relaxed);
    static ULONGLONG deadline{};
    static bool previousKey{};
    const bool key = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    bool manual = key && !previousKey && binding!=8;
    previousKey = key;
    if (manual) {
        DWORD pid{};
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        manual = pid == GetCurrentProcessId();
    }
    const auto now = GetTickCount64();
    if (!manual && ((flags & 3u)!=3u || now < deadline)) return;
    deadline = now + 500;
    unsigned write = head.load(std::memory_order_relaxed);
    unsigned next = (write+1) % queue.size();
    if (next == tail.load(std::memory_order_acquire)) { ++dropped; return; }
    queue[write] = {uds::capture(runtime,engine),manual,now};
    if (manual) uds::captureLE3MenuProbe(runtime,engine,queue[write].menuProbe);
    head.store(next,std::memory_order_release);
#else
    uds::updateLE3Cards(runtime,engine,(flags & 1)!=0,flags & uds::displayMask);
#endif
}

struct FileState {
    std::optional<fs::file_time_type> candidate, processed;
};
enum class IniState { Unchanged, Defaults, Loaded, Invalid, Unreadable };
std::mutex settingsMutex;
unsigned optionFlags(const uds::Settings& settings) {
    unsigned flags=(settings.enabled ? 1u : 0u) | settings.display | (settings.hotkey<<hotkeyShift);
#ifdef UDS_LE3_DIAGNOSTICS
    if (settings.automatic) flags|=2u;
#endif
    return flags;
}
IniState reload(const fs::path& path, FileState& state, bool startup = false) {
    std::lock_guard lock(settingsMutex);
    std::error_code ec;
    auto modified = fs::last_write_time(path,ec);
    if (ec) {
        state = {};
        if (startup && ec == std::errc::no_such_file_or_directory) {
            options.store(optionFlags({}));
            return IniState::Defaults;
        }
        return IniState::Unreadable;
    }
    if (state.processed == modified) return IniState::Unchanged;
    if (!startup && state.candidate != modified) { state.candidate = modified; return IniState::Unchanged; }
    const auto text=uds::readIni(path);
    if (!text) return IniState::Unreadable;
    const auto settings=uds::parseSettings(*text);
    if (settings) options.store(optionFlags(*settings));
    else OutputDebugStringW(L"Dynamic Stats: invalid INI, keeping previous settings.\n");
    state.processed = modified;
    return settings ? IniState::Loaded : IniState::Invalid;
}

bool saveDisplaySettings(const fs::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey) {
    std::lock_guard lock(settingsMutex);
    const auto result=uds::saveSettingsFile(path,initial,draft,initialHotkey,hotkey);
    if (result.updated) options.store(optionFlags(*result.updated));
    return result.success;
}

bool saveInGameSettings(uds::InGameSettingsValues before, uds::InGameSettingsValues after, void* path) {
    return saveDisplaySettings(*static_cast<const fs::path*>(path), before.display, after.display,
        before.hotkey, after.hotkey);
}

DWORD WINAPI runWorker(void*) noexcept {
    try {
        while (!ready.load(std::memory_order_acquire)) {
            if (WaitForSingleObject(stopEvent,25) != WAIT_TIMEOUT) return 0;
        }
        wchar_t dll[32768];
        auto length = GetModuleFileNameW(module,dll,static_cast<DWORD>(std::size(dll)));
        if (!length || length >= std::size(dll)) return 1;
        auto ini = fs::path(dll).parent_path() / L"DynamicStats.ini";
        FileState config;
        [[maybe_unused]] const auto initialIni=reload(ini,config,true);
#ifdef UDS_SETTINGS_DIAGNOSTICS
        char info[128]{};
        const auto flags=options.load();
        constexpr const char* states[]={"unchanged","defaults","loaded","invalid","unreadable"};
        std::snprintf(info,sizeof(info),"Settings INI=%s; stats enabled=%s; hotkey=F%u.",
            states[static_cast<unsigned>(initialIni)],flags&1u ? "yes" : "no",settingsFunctionKey(flags));
        logSettingsDiagnostic(module,info);
#endif
        const HANDLE events[]{stopEvent,settingsRequestEvent};
        ULONGLONG nextReload{};
#ifdef UDS_LE3_DIAGNOSTICS
        auto folder = fs::temp_directory_path() / "UniversalDynamicStats";
        fs::create_directories(folder);
        FILETIME ft; GetSystemTimeAsFileTime(&ft);
        auto run = (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        auto filename = "LE"+std::to_string(game)+"-"+std::to_string(run)+"-"+std::to_string(GetCurrentProcessId())+".jsonl";
        std::ofstream log(folder / filename,std::ios::binary);
        log.exceptions(std::ios::badbit | std::ios::failbit);
        log << "{\"schema\":1,\"plugin\":\"" UDS_VERSION "\",\"game\":" << game << ",\"run\":\"" << run << "\"}\n" << std::flush;
        const char* iniStates[]={"unchanged","defaults","loaded","invalid","unreadable"};
        const auto initialFlags=options.load();
        log << "{\"ini\":\"" << iniStates[static_cast<unsigned>(initialIni)]
            << "\",\"enabled\":" << (initialFlags&1u ? "true" : "false")
            << ",\"autoCapture\":" << (initialFlags&2u ? "true" : "false")
            << ",\"settingsHotkey\":\"F" << settingsFunctionKey(initialFlags) << "\"}\n" << std::flush;
        constexpr const char* menuStages[]={"idle","allocator_missing","bind_failed","waiting_for_data",
            "no_weapon","unresolved_weapon","loadout","details","store","summary_incomplete",
            "details_text_only","store_text_only","weapon_mods","weapon_mods_incomplete","armor","armor_incomplete",
            "mwm_bench_fields_missing","mwm_bench_movie_missing","mwm_loadout"};
        auto lastMenu=uds::LE3MenuStatus::Idle;
        std::string last;
#endif
        bool stop = false;
        while (!stop) {
            const DWORD delay = uds::inGameSettingsActive() ? 25 : 250;
            const auto wake=WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,delay);
            stop=wake==WAIT_OBJECT_0 || wake==WAIT_FAILED;
            if (!stop) {
                const auto now=GetTickCount64();
                if (now>=nextReload) {
                    reload(ini,config);
                    nextReload=now+250;
                }
#ifndef UDS_SHARED_SETTINGS
                const auto flags=options.load();
                constexpr unsigned menuFlags=
#ifdef SDK_TARGET_LE2
                    uds::displayMask;
#else
                    uds::RoundRpm|uds::RoundDamage;
#endif
                uds::pumpInGameSettings(*backendSPI,{flags & menuFlags,settingsFunctionKey(flags)},
                    saveInGameSettings,&ini);
#endif
            }
#ifdef UDS_LE3_DIAGNOSTICS
            auto lost = dropped.exchange(0);
            const auto menu=menuStatus.load(std::memory_order_relaxed);
            if (menu!=lastMenu) {
                lastMenu=menu;
                log << "{\"tickMs\":" << GetTickCount64() << ",\"menu\":\""
                    << menuStages[static_cast<unsigned>(menu)] << "\"}\n" << std::flush;
            }
            if (lost) log << "{\"dropped\":" << lost << "}\n" << std::flush;
            auto read = tail.load(std::memory_order_relaxed);
            const auto limit = head.load(std::memory_order_acquire);
            while (read != limit) {
                const auto& sample = queue[read];
                auto data = uds::snapshotJson(sample.snapshot);
                if (sample.manual || data != last) {
                    log << "{\"tickMs\":" << sample.tick << ",\"manual\":" << (sample.manual?"true":"false")
                        << ",\"sample\":" << data;
                    if (sample.menuProbe[0]) log << ",\"uiProbe\":\"" << sample.menuProbe.data() << '"';
                    log << "}\n" << std::flush;
                    last = std::move(data);
                }
                read = (read+1) % queue.size();
                tail.store(read,std::memory_order_release);
            }
#endif
        }
    } catch (...) {
        options.store(0);
        OutputDebugStringW(L"Dynamic Stats: worker unavailable.\n");
        return 1;
    }
    return 0;
}

bool matchesAlternateExecutable() noexcept {
    try {
        wchar_t path[32768]{};
        const auto length=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
        if (!length || length>=std::size(path)) return false;
        std::ifstream file(fs::path(path),std::ios::binary|std::ios::ate);
        if (!file || file.tellg()!=alternate.fileSize || !file.seekg(0)) return false;

        struct Hash {
            BCRYPT_HASH_HANDLE handle{};
            ~Hash() { if (handle) BCryptDestroyHash(handle); }
        } hash;
        if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&hash.handle,nullptr,0,nullptr,0,0)!=0) return false;
        std::array<BYTE,65536> buffer;
        while (file) {
            file.read(reinterpret_cast<char*>(buffer.data()),buffer.size());
            const auto count=file.gcount();
            if (count && BCryptHashData(hash.handle,buffer.data(),static_cast<ULONG>(count),0)!=0) return false;
        }
        std::array<BYTE,32> digest;
        if (!file.eof() || file.bad() || BCryptFinishHash(hash.handle,digest.data(),static_cast<ULONG>(digest.size()),0)!=0)
            return false;
        constexpr char hex[]="0123456789ABCDEF";
        for (size_t i=0;i<digest.size();++i) {
            if (hex[digest[i]>>4]!=alternate.sha256[2*i] || hex[digest[i]&0xf]!=alternate.sha256[2*i+1])
                return false;
        }
        return true;
    } catch (...) { return false; }
}

const void* resolve(ISharedProxyInterface* spi, char* pattern, const BYTE* base, size_t mappedSize, size_t needed) {
    void* found{};
    if (spi->FindPattern(&found,pattern) != SPIReturn::Success || !found) return nullptr;
    auto at = reinterpret_cast<uintptr_t>(found), start = reinterpret_cast<uintptr_t>(base);
    if (at < start || at-start > mappedSize-7) return nullptr;
    int32_t displacement{};
    std::memcpy(&displacement, static_cast<const BYTE*>(found)+3,sizeof displacement);
    auto target = at+7+displacement;
    if (target < start || target-start > mappedSize-needed) return nullptr;
    return reinterpret_cast<const void*>(target);
}
void stopWorker() {
    if (worker) { SetEvent(stopEvent); WaitForSingleObject(worker,INFINITE); CloseHandle(worker); worker=nullptr; }
    if (stopEvent) { CloseHandle(stopEvent); stopEvent=nullptr; }
    if (settingsRequestEvent) { CloseHandle(settingsRequestEvent); settingsRequestEvent=nullptr; }
}
bool attachFailure([[maybe_unused]] const char* reason) noexcept {
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    logLE2Attach(reason);
#elif defined(UDS_LE3_DIAGNOSTICS)
    logLE3Attach(module, reason);
#elif defined(UDS_SETTINGS_DIAGNOSTICS)
    logSettingsDiagnostic(module,reason);
#endif
    return false;
}
}

namespace uds {
bool saveMenuSettings(const fs::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey) {
    return saveDisplaySettings(path, initial, draft, initialHotkey, hotkey);
}

bool attachBackend(ISharedProxyInterface* InterfacePtr,HMODULE dll) {
    if (installed || !dll) return attachFailure("Backend is already installed or has no module handle.");
    module=dll;
    const auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
#if defined(UDS_LE2_ATTACH_DIAGNOSTIC) || defined(UDS_LE3_DIAGNOSTICS)
    char details[192]{};
    std::snprintf(details,sizeof(details),"Executable PE timestamp: 0x%08lX (expected 0x%08lX). Image size: 0x%08lX (expected 0x%08lX).",
        nt->FileHeader.TimeDateStamp,stamp,nt->OptionalHeader.SizeOfImage,imageSize);
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    logLE2Attach(details);
#else
    logLE3Attach(module, details);
#endif
#endif
    const auto mappedSize=nt->OptionalHeader.SizeOfImage;
    if (nt->FileHeader.TimeDateStamp!=stamp)
        return attachFailure("Unsupported executable identity.");
    const bool alternateImage=mappedSize==alternate.imageSize;
    if (mappedSize!=imageSize && (!alternateImage || !matchesAlternateExecutable()))
        return attachFailure("Unsupported executable identity.");
#ifdef UDS_SETTINGS_DIAGNOSTICS
    logSettingsDiagnostic(module,alternateImage ? "Alternate executable fingerprint matched." :
        "Standard executable identity matched.");
#endif
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    if (alternateImage) logLE2Attach("Alternate executable fingerprint matched.");
#elif defined(UDS_LE3_DIAGNOSTICS)
    logLE3Attach(module, alternateImage ? "Alternate executable fingerprint matched." : "Standard executable identity matched.");
#endif
    runtime.objects = resolve(InterfacePtr,objectsSignature,base,mappedSize,16);
    runtime.pools = resolve(InterfacePtr,namesSignature,base,mappedSize,8*sizeof(void*));
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    std::snprintf(details,sizeof(details),"Object table: %s. Name pool: %s.",
        runtime.objects ? "resolved" : "unavailable",runtime.pools ? "resolved" : "unavailable");
    logLE2Attach(details);
#elif defined(UDS_LE3_DIAGNOSTICS)
    std::snprintf(details,sizeof(details),"Object table: %s. Name pool: %s.",
        runtime.objects ? "resolved" : "unavailable",runtime.pools ? "resolved" : "unavailable");
    logLE3Attach(module, details);
#endif
    if (!runtime.objects || !runtime.pools) return attachFailure("SDK object-table or name-pool signature unavailable.");
    char allocator[]="48 8B 0D ?? ?? ?? ?? 48 8B 01 44 8B C3 48 8B D7";
    const auto slot=resolve(InterfacePtr,allocator,base,mappedSize,sizeof(void*));
#ifdef UDS_LE3_DIAGNOSTICS
    logLE3Attach(module, slot ? "Game allocator: resolved." : "Game allocator: unavailable.");
#endif
    if (alternateImage && (runtime.objects!=base+alternate.objects || runtime.pools!=base+alternate.names
        || slot!=base+alternate.allocator)) return attachFailure("Alternate executable data addresses did not match.");
#ifdef SDK_TARGET_LE2
    uds::bindMenuAllocator(slot);
#else
    uds::bindLE3CardAllocator(slot);
#endif
    auto target = const_cast<BYTE*>(base+tickRva);
    DWORD64 image{};
    auto fn = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(target),&image,nullptr);
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    std::snprintf(details,sizeof(details),"Engine tick boundary: %s. First byte: 0x%02X.",
        fn && image==reinterpret_cast<DWORD64>(base) && fn->BeginAddress==tickRva ? "matched" : "unmatched",
        static_cast<unsigned>(target[0]));
    logLE2Attach(details);
#elif defined(UDS_LE3_DIAGNOSTICS)
    std::snprintf(details,sizeof(details),"Engine tick RVA 0x%lX. First byte: 0x%02X. Unwind entry RVA: 0x%lX. Image: %s.",
        tickRva,static_cast<unsigned>(target[0]),fn ? fn->BeginAddress : 0ul,
        !fn ? "unavailable" : image==reinterpret_cast<DWORD64>(base) ? "game" : "different");
    logLE3Attach(module, details);
#endif
    if (!fn || image!=reinterpret_cast<DWORD64>(base) || fn->BeginAddress!=tickRva
        || target[0]==0xe9 || target[0]==0xeb || target[0]==0xff || target[0]==0xcc)
        return attachFailure("Engine tick entry failed its boundary or existing-hook check.");
    if (alternateImage && (fn->EndAddress!=alternate.tickEnd || fn->UnwindData!=alternate.tickUnwind
        || std::memcmp(target,alternateTickEntry,sizeof(alternateTickEntry))!=0))
        return attachFailure("Alternate executable tick entry did not match.");
    stopEvent = CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (!stopEvent) return attachFailure("Could not create worker stop event.");
    settingsRequestEvent = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if (!settingsRequestEvent) { stopWorker(); return attachFailure("Could not create settings event."); }
    backendSPI=InterfacePtr;
    worker = CreateThread(nullptr,0,runWorker,nullptr,0,nullptr);
    if (!worker) { stopWorker(); return attachFailure("Could not start worker."); }
    const auto hookStatus=InterfacePtr->InstallHook(hookName,target,reinterpret_cast<void*>(&tick),&original);
#ifdef UDS_LE2_ATTACH_DIAGNOSTIC
    std::snprintf(details,sizeof(details),"SPI InstallHook returned %d.",static_cast<int>(hookStatus));
    logLE2Attach(details);
#elif defined(UDS_LE3_DIAGNOSTICS)
    std::snprintf(details,sizeof(details),"SPI InstallHook returned %d.",static_cast<int>(hookStatus));
    logLE3Attach(module, details);
#endif
    if (hookStatus!=SPIReturn::Success) {
        stopWorker();
        return attachFailure("SPI refused the engine tick hook.");
    }
#ifdef UDS_LE3_DIAGNOSTICS
    uds::traceInGameSettings([](const char* message) { logLE3Attach(module,message); });
#endif
#ifdef UDS_SETTINGS_DIAGNOSTICS
    logSettingsDiagnostic(module,"Engine tick hook installed.");
    uds::traceInGameSettings([](const char* message) { logSettingsDiagnostic(module,message); });
#endif
#ifndef UDS_SHARED_SETTINGS
    uds::startInGameSettings(*InterfacePtr);
#endif
    installed=true;
    ready.store(true,std::memory_order_release);
#ifdef UDS_LE3_DIAGNOSTICS
    logLE3Attach(module, "LE3 attached successfully.");
#endif
    return true;
}
bool detachBackend(ISharedProxyInterface* InterfacePtr) {
    options.store(0);
    if (installed && (!InterfacePtr || InterfacePtr->UninstallHook(hookName)!=SPIReturn::Success)) return false;
    installed=false;
    stopWorker();
    ready.store(false,std::memory_order_release);
    if (InterfacePtr && !uds::stopInGameSettings(*InterfacePtr)) return false;
    backendSPI=nullptr;
    return true;
}
}

