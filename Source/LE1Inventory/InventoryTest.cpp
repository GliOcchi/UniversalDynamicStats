#include <Windows.h>
#include <SPI.h>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>
#include <string_view>
#include "TargetSDK.hpp"
#include "FullAutoStats.hpp"
#include "InventoryPreview.generated.hpp"
#ifdef UDS_LE1_UNIVERSAL
#include "AsiLocale.hpp"
#include "InGameSettings.hpp"
#include "SettingsFile.hpp"
#endif

namespace {
#ifdef UDS_LE1_UNIVERSAL
constexpr char hookName[] = "UniversalDynamicStats.LE1.Inventory";
#else
constexpr char hookName[] = "UniversalDynamicStats.LE1.InventoryTest";
#endif
constexpr DWORD steamTimestamp = 0x60aeefa2;
constexpr DWORD steamImageSize = 0x1db8000;
#ifndef UDS_LE1_UNIVERSAL
#ifdef UDS_LE1_PREVIEW_DIAGNOSTIC
wchar_t testVersion[]=L"0.3.7-preview-diag";
constexpr char startupMessage[]="Universal Dynamic Stats LE1 Inventory Preview Diagnostic 0.3.7";
constexpr wchar_t logFileName[]=L"DynamicStatsLE1-Preview-Diagnostic.log";
#else
wchar_t testVersion[]=L"0.3.7";
constexpr char startupMessage[]="Universal Dynamic Stats LE1 Inventory Test 0.3.7";
constexpr wchar_t logFileName[]=L"DynamicStatsLE1-Test.log";
#endif
constexpr unsigned char pistolType = 0; // EBioItemWeaponRangedType
#endif
// LE1 SFXWeaponStatsBase.FireModes.
enum FireMode : unsigned char { SemiAuto=1, FullAuto=2, Burst=3, Ramping=4 };
HMODULE module{};
void* original{};
bool installed{};
const TArray<UObject*>* objects{};
std::atomic<bool> previewMovieReady{};

#ifdef UDS_LE1_UNIVERSAL
constexpr unsigned enabledFlag=1;
std::atomic<unsigned> displayFlags{enabledFlag|uds::ShowExtraStats};
std::mutex settingsMutex;
HANDLE settingsStop{}, settingsThread{};

struct SettingsWorker {
    std::filesystem::path path;
    uds::Settings settings;
};

void applyDisplaySettings(const uds::Settings& settings) noexcept {
    displayFlags.store((settings.enabled ? enabledFlag : 0) | (settings.display & uds::ShowExtraStats),
        std::memory_order_relaxed);
}

bool saveSettings(uds::InGameSettingsValues initial, uds::InGameSettingsValues draft, void* context) {
    auto& worker=*static_cast<SettingsWorker*>(context);
    std::lock_guard lock(settingsMutex);
    const auto result=uds::saveSettingsFile(worker.path,initial.display,draft.display,initial.hotkey,draft.hotkey);
    if (result.updated) {
        worker.settings=*result.updated;
        applyDisplaySettings(worker.settings);
    }
    return result.success;
}

DWORD WINAPI runSettings(void* context) noexcept {
    try {
        auto& spi=*static_cast<ISharedProxyInterface*>(context);
        wchar_t dll[32768]{};
        const auto length=GetModuleFileNameW(module,dll,ARRAYSIZE(dll));
        if (!length || length>=ARRAYSIZE(dll)) return 1;
        SettingsWorker worker{std::filesystem::path(dll).parent_path() / L"DynamicStats.ini",{}};
        namespace fs=std::filesystem;
        std::optional<fs::file_time_type> observed;
        ULONGLONG nextCheck{};
        unsigned previousBinding{};
        bool previousKey{};
        for (;;) {
            const auto now=GetTickCount64();
            if (now>=nextCheck) {
                nextCheck=now+250;
                std::lock_guard lock(settingsMutex);
                std::error_code error;
                const auto modified=fs::last_write_time(worker.path,error);
                if (!error && observed!=modified) {
                    if (const auto text=uds::readIni(worker.path)) {
                        if (const auto settings=uds::parseSettings(*text)) {
                            worker.settings=*settings;
                            applyDisplaySettings(worker.settings);
                            observed=modified;
                        }
                    }
                }
            }
#ifndef UDS_SHARED_SETTINGS
            const auto binding=worker.settings.hotkey;
            const bool key=(GetAsyncKeyState(VK_F1+binding-1)&0x8000)!=0;
            if (key && !previousKey && binding==previousBinding) {
                const auto window=GetForegroundWindow();
                DWORD pid{};
                GetWindowThreadProcessId(window,&pid);
                if (pid==GetCurrentProcessId() && GetAncestor(window,GA_ROOTOWNER)==window)
                    uds::requestInGameSettings(window);
            }
            previousKey=key;
            previousBinding=binding;
            uds::pumpInGameSettings(spi,{worker.settings.display & uds::ShowExtraStats,binding},saveSettings,&worker);
#endif
            if (WaitForSingleObject(settingsStop,25)!=WAIT_TIMEOUT) return 0;
        }
    } catch (...) { return 1; }
}

void startSettings(ISharedProxyInterface& spi) {
    settingsStop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (!settingsStop) return;
    settingsThread=CreateThread(nullptr,0,runSettings,&spi,0,nullptr);
    if (!settingsThread) {
        CloseHandle(settingsStop);
        settingsStop=nullptr;
    }
}

void stopSettingsWorker() {
    if (!settingsThread) return;
    SetEvent(settingsStop);
    WaitForSingleObject(settingsThread,INFINITE);
    CloseHandle(settingsThread);
    CloseHandle(settingsStop);
    settingsThread=settingsStop=nullptr;
}
#else
std::filesystem::path logPath;

void writeLog(const std::string& line, bool first = false) noexcept {
    try {
        if (first) {
            wchar_t path[32768]{};
            const auto length = GetModuleFileNameW(module,path,ARRAYSIZE(path));
            if (length && length < ARRAYSIZE(path))
                logPath = std::filesystem::path(path).parent_path() / logFileName;
        }
        if (!logPath.empty()) {
            std::ofstream file(logPath, first ? std::ios::trunc : std::ios::app);
            file << line << '\n';
        }
    } catch (...) {}
}
#endif

bool fail([[maybe_unused]] const char* message) noexcept {
#ifndef UDS_LE1_UNIVERSAL
    writeLog(message);
#endif
    return false;
}

bool nameIs(const SFXName& value, std::string_view name) {
    if (value.Number!=0) return false;
    const auto* pool=reinterpret_cast<const BYTE*>(SFXName::GBioNamePools[value.Chunk]);
    if (!pool) return false;
    const auto* entry=reinterpret_cast<const SFXNameEntry*>(pool+value.Offset);
    return !entry->IsUnicode() && entry->Index.Length == name.size()
        && _strnicmp(entry->AnsiName,name.data(),name.size()) == 0;
}

bool nameIs(const UObject* object, std::string_view name) {
    return object && nameIs(object->Name,name);
}

UField* fieldNamed(const UStruct* owner, std::string_view name, std::string_view type) {
    auto* child = owner->Children;
    for (unsigned i = 0; child && i < 128; ++i, child = child->Next) {
        if (nameIs(child,name) && nameIs(child->Class,type)) return child;
    }
    return nullptr;
}

UObject* localObject(const FFrame& frame, const char* name) {
    const auto* property = static_cast<UProperty*>(fieldNamed(frame.Node,name,"ObjectProperty"));
    constexpr auto objectSize = static_cast<int>(sizeof(UObject*));
    if (!property || property->ElementSize != objectSize || !frame.Locals
        || frame.Node->PropertySize < objectSize
        || property->Offset < 0 || property->Offset > frame.Node->PropertySize - objectSize)
        return nullptr;
    UObject* object{};
    std::memcpy(&object,frame.Locals+property->Offset,sizeof(object));
    return object;
}

std::optional<int> localInt(const FFrame& frame, const char* name) {
    const auto* property=static_cast<UProperty*>(fieldNamed(frame.Node,name,"IntProperty"));
    constexpr auto size=static_cast<int>(sizeof(int));
    if (!property || property->ElementSize!=size || !frame.Locals
        || frame.Node->PropertySize<size || property->Offset<0 || property->Offset>frame.Node->PropertySize-size)
        return {};
    int value{};
    std::memcpy(&value,frame.Locals+property->Offset,sizeof(value));
    return value;
}

UClass* ancestor(UClass* cls, std::string_view name) {
    for (unsigned i=0; cls && i<32; ++i, cls=static_cast<UClass*>(cls->SuperField))
        if (nameIs(cls,name)) return cls;
    return nullptr;
}

UClass* gameClass(std::string_view package, std::string_view name) {
    if (!objects || !objects->GetData() || objects->Count()>2000000) return nullptr;
    for (auto* object : *objects)
        if (nameIs(object,name) && nameIs(object->Class,"Class") && nameIs(object->Outer,package))
            return static_cast<UClass*>(object);
    return nullptr;
}

template<class Params, class Result>
bool invoke(UObject& receiver, const UStruct* owner, const char* name, Params& params, Result Params::*output) {
    if (!owner) return false;
    auto* function=static_cast<UFunction*>(fieldNamed(owner,name,"Function"));
    const auto offset=reinterpret_cast<const BYTE*>(&(params.*output))-reinterpret_cast<const BYTE*>(&params);
    if (!function || function->ReturnValueOffset!=offset
        || function->ParmsSize<offset+sizeof(Result) || function->ParmsSize>sizeof(Params))
        return false;
    receiver.ProcessEvent(function,&params);
    return true;
}

float readValue(USFXWeaponStatsBase& stats, UBioItemWeaponRanged& item, UClass& owner, const char* name) {
    struct Params { UBioItemWeaponRanged* item; float value; };
    Params params{&item,std::numeric_limits<float>::quiet_NaN()};
    invoke(stats,&owner,name,params,&Params::value);
    return params.value;
}

uds::le1::WeaponReadings readWeapon(USFXWeaponStatsBase& stats, UBioItemWeaponRanged& item, UClass& owner) {
    return {readValue(stats,item,owner,"GetDamageFromItem"),readValue(stats,item,owner,"GetRateOfFireFromItem"),
        readValue(stats,item,owner,"GetHeatPerShotFromItem")};
}

std::optional<uds::le1::FullAutoStats> weaponTiming(const USFXWeaponStatsBase& stats,
                                                   uds::le1::WeaponReadings readings) {
    // Comparative Weaponry's semi-auto heat rating uses at least 0.35 s per shot.
    // Keep the reported RPM intact when applying that cadence to heat.
    if (stats.FireMode==SemiAuto && std::isfinite(readings.rpm))
        readings.rpm=std::min(readings.rpm,60.f/0.35f);
    return uds::le1::fullAutoStats(readings,stats.HeatLossRate,stats.OverheatedHeatLossRate,
                                  stats.PelletSpread.Count());
}

struct EffectiveWeaponStats {
    int coldShots;
    double burst, sustained, accuracy;
};

std::optional<EffectiveWeaponStats> calculate(USFXWeaponStatsBase& stats, UBioItemWeaponRanged& item,
                                             UClass& owner, uds::le1::WeaponReadings weapon) {
    if (stats.FireMode<SemiAuto || stats.FireMode>Ramping) return {};
    const auto pellets=stats.PelletSpread.Count();
    auto timing=stats.FireMode==Burst
        ? uds::le1::burstStats(weapon,stats.HeatLossRate,stats.OverheatedHeatLossRate,pellets,
            stats.RoundsPerBurst,stats.MinRefireTime)
        : weaponTiming(stats,weapon);
    if (!timing) return {};
    if (stats.FireMode==SemiAuto) {
        timing->burst=uds::le1::semiautomaticBurstDps(weapon,pellets);
    } else if (stats.FireMode==Ramping) {
        if (!std::isfinite(stats.RampFireTime) || stats.RampFireTime<=0.f ||
            !std::isfinite(stats.RampFirePct) || stats.RampFirePct<0.f || stats.RampFirePct>1.f) return {};
        const double ramp=stats.RampFirePct;
        timing->burst*=std::min(1.,1.-ramp+ramp/stats.RampFireTime);
        if (timing->coldShots!=999 && stats.OverheatedHeatLossRate>0.f) {
            const auto heatCycle=readValue(stats,item,owner,"GetHeatsinkEfficiencyValue");
            if (std::isfinite(heatCycle) && heatCycle>=0.f) timing->sustained=heatCycle;
        }
    }
    const double accuracy=readValue(stats,item,owner,"GetAccuracyRatingValue");
    return EffectiveWeaponStats{timing->coldShots,timing->burst,timing->sustained,accuracy};
}

void appendStats(FString& result, uds::le1::WeaponReadings weapon, const EffectiveWeaponStats& stats,
                 std::wstring_view prefix={}) {
    // Enhanced Inventory reads the last occurrence of a key from the record.
    auto values=std::format(L";{0}dmg={1:.3f};{0}rof={2:.3f};{0}hps={3:.6f};{0}sh={4}",
        prefix,weapon.damage,weapon.rpm,weapon.heat,stats.coldShots);
    if (std::isfinite(stats.burst) && stats.burst>=0.) values+=std::format(L";{}dps={:.0f}",prefix,stats.burst);
    if (std::isfinite(stats.sustained) && stats.sustained>=0.) values+=std::format(L";{}sec={:.1f}",prefix,stats.sustained);
    if (std::isfinite(stats.accuracy) && stats.accuracy>=0. && stats.accuracy<=100.)
        values+=std::format(L";{}acc={:.0f}",prefix,stats.accuracy);
    result.Append(values.c_str());
}

struct StatsLink {
    UBioItemWeaponRanged* item{};
    USFXWeaponStatsBase* stats{};
    int statsIndex{-1};
    UClass* baseClass{};
};
thread_local StatsLink* requestedWeapon{};

bool liveAt(const UObject* object, int index) {
    return objects && objects->GetData() && index>=0 && static_cast<unsigned>(index)<objects->Count()
        && objects->GetData()[index]==object;
}

struct DescribeItem {
    UBioItem* item;
    UBioItem* base;
    FString result;
};

bool stringResult(const FFrame& frame, const FString& result) {
    const auto* property=static_cast<UProperty*>(fieldNamed(frame.Node,"ReturnValue","StrProperty"));
    return property && property->ElementSize==sizeof(FString) && result.Length()>=4
        && result.Length()<=4096 && GMalloc && *GMalloc;
}

bool hasAttachment(std::wstring_view record) {
    const auto flagStart=record.find(L";xo=");
    if (flagStart==record.npos) return false;
    const auto flags=record.substr(flagStart+4);
    return flags.substr(0,flags.find(L';')).find(L'1')!=flags.npos;
}

void updateWeapon(const FFrame& frame, FString& result) {
    auto* rawItem = localObject(frame,"RangedItem");
    if (!rawItem || !ancestor(rawItem->Class,"BioItemWeaponRanged")) return;
    auto& item = *static_cast<UBioItemWeaponRanged*>(rawItem);
#ifndef UDS_LE1_UNIVERSAL
    const bool pistol=item.m_eWeaponRangedType==pistolType;
#endif
    auto* rawStats = localObject(frame,"St");
    if (!rawStats) {
#ifndef UDS_LE1_UNIVERSAL
        static unsigned missingPistolBindings=0;
        if (pistol && missingPistolBindings<6) {
            ++missingPistolBindings;
            writeLog(std::format("Pistol item {} manufacturer {}: Enhanced Inventory supplied no weapon stats binding.",
                                 item.m_nID,item.m_manufacturer));
        }
#endif
        return;
    }
    auto* baseClass=ancestor(rawStats->Class,"SFXWeaponStatsBase");
    constexpr int statsSize = offsetof(USFXWeaponStatsBase,FireMode) + sizeof(USFXWeaponStatsBase::FireMode);
    if (!baseClass || rawStats->Class->PropertySize<statsSize) return;
    auto& stats = *static_cast<USFXWeaponStatsBase*>(rawStats);
    if (stats.FireMode<SemiAuto || stats.FireMode>Ramping || stats.PelletSpread.Count()>64) return;
    if (requestedWeapon && requestedWeapon->item==&item) {
        if (liveAt(&stats,stats.ObjectInternalInteger))
            *requestedWeapon={&item,&stats,stats.ObjectInternalInteger,baseClass};
        return;
    }
    if (!stringResult(frame,result)) return;
    const auto record = static_cast<std::wstring_view>(result);
    if (!record.starts_with(L"k=w;") || record.find(L";xo=")==record.npos) return;
#ifndef UDS_LE1_UNIVERSAL
    const auto base=weaponTiming(stats,{stats.Damage,stats.RateOfFire,stats.HeatPerShot});
    if (!base) return;
    const bool terminator = nameIs(rawStats->Class,"SFXWeaponStats_Terminator");
    static unsigned remainingLogLines = 48;
    static std::string lastLine;
#endif
    const auto weapon=readWeapon(stats,item,*baseClass);
    const auto effective=calculate(stats,item,*baseClass,weapon);
#ifndef UDS_LE1_UNIVERSAL
    const auto [damage,rpm,heat]=weapon;
    if (pistol) {
        static unsigned remainingPistolLines=24;
        static std::string lastPistolLine;
        if (remainingPistolLines) {
            const auto line=std::format("Pistol item {}, manufacturer {}, fire mode {}: damage {:.3f} -> {:.3f}, "
                "RPM {:.3f} -> {:.3f}, heat {:.6f} -> {:.6f}, cold shots {} -> {}.",item.m_nID,
                item.m_manufacturer,static_cast<unsigned>(stats.FireMode),stats.Damage,damage,stats.RateOfFire,rpm,
                stats.HeatPerShot,heat,base->coldShots,effective ? effective->coldShots : 0);
            if (line!=lastPistolLine) {
                writeLog(line);
                lastPistolLine=line;
                --remainingPistolLines;
            }
        }
    }
#endif
    if (!effective) {
#ifndef UDS_LE1_UNIVERSAL
        if (terminator && remainingLogLines && lastLine != "Terminator getters did not resolve.") {
            lastLine = "Terminator getters did not resolve.";
            writeLog(lastLine);
            --remainingLogLines;
        }
#endif
        return;
    }
    appendStats(result,weapon,*effective);
#ifndef UDS_LE1_UNIVERSAL
    if (terminator && remainingLogLines) {
        const auto line = std::format("Terminator ratings: damage {:.3f} -> {:.3f}, RPM {:.3f} -> {:.3f}, heat {:.6f} -> {:.6f}, cold shots {} -> {}, burst DPS {:.2f}, sustained DPS {:.2f}.",
            stats.Damage,damage,stats.RateOfFire,rpm,stats.HeatPerShot,heat,base->coldShots,effective->coldShots,
            effective->burst,effective->sustained);
        if (line==lastLine) return;
        writeLog(line);
        lastLine = line;
        --remainingLogLines;
    }
#endif
}

constexpr wchar_t inventoryResource[]=L"GUI_SF_EnhancedInventory.PCInventory";
struct InventoryMovieRoute {
    UGFxMovieInfo* movie{};
    int movieIndex{-1};
    UBioSFManager* manager{};
    int managerIndex{-1};
    std::wstring resource;
};
InventoryMovieRoute inventoryMovieRoute;

FSFHandlerTemplate* inventoryTemplate(UObject& object) {
    const auto* owner=ancestor(object.Class,"BioSFManager");
    const auto* library=owner ? static_cast<UProperty*>(fieldNamed(owner,"HandlerLibrary","ArrayProperty")) : nullptr;
    constexpr int offset=offsetof(UBioSFManager,HandlerLibrary);
    if (!library || library->Offset!=offset || library->ElementSize<sizeof(TArray<FSFHandlerTemplate>)
        || object.Class->PropertySize<offset+sizeof(TArray<FSFHandlerTemplate>)) return nullptr;
    auto& entries=static_cast<UBioSFManager&>(object).HandlerLibrary;
    if (!entries.GetData() || entries.Count()>512) return nullptr;
    for (auto& entry : entries)
        if (nameIs(entry.Tag,"Inventory")) return &entry;
    return nullptr;
}

UObject* loadMovieResource(UObject& context, UClass& movieClass, const wchar_t* path) {
#pragma pack(push,4)
    struct LoadMovie { FString path; UClass* type; unsigned mayFail; UObject* result{}; };
#pragma pack(pop)
    static_assert(offsetof(LoadMovie,result)==0x1C);
    LoadMovie params{FString(path),&movieClass,1};
    return invoke(context,ancestor(context.Class,"Object"),"DynamicLoadObject",params,&LoadMovie::result) ? params.result : nullptr;
}

bool installPreviewAction(TArray<unsigned char>& data) {
    constexpr unsigned length=uds::le1::movieSize;
    constexpr unsigned offset=uds::le1::previewInsertion;
    constexpr unsigned actionSize=sizeof(uds::le1::previewAction);
    constexpr unsigned newLength=length+actionSize;
    if (!data.GetData()) return false;
    if (data.Count()==newLength && !std::memcmp(data.GetData()+offset,uds::le1::previewAction,actionSize)) return true;
    if (data.Count()!=length) return false;
    std::uint64_t hash=14695981039346656037ULL;
    for (const auto byte : data) hash=(hash^byte)*1099511628211ULL;
    if (hash!=uds::le1::movieFingerprint) return false;
    data.Resize(newLength);
    auto* bytes=data.GetData();
    std::memmove(bytes+offset+actionSize,bytes+offset,length-offset);
    std::memcpy(bytes+offset,uds::le1::previewAction,actionSize);
    std::memcpy(bytes+4,&newLength,sizeof(newLength));
    return true;
}

void enablePreviewMovie(UObject& context, const FFrame& frame) {
    previewMovieReady.store(false,std::memory_order_relaxed);
    auto* manager=localObject(frame,"Manager");
    auto* entry=manager && liveAt(manager,manager->ObjectInternalInteger) ? inventoryTemplate(*manager) : nullptr;
    if (!entry || !GMalloc || !*GMalloc) return;
    auto& route=inventoryMovieRoute;
    const bool wasRouted=!route.resource.empty() && entry->PanelResource.Equals(route.resource.c_str(),true);
    if (!wasRouted && !entry->PanelResource.Equals(inventoryResource,true)) return;
    if (wasRouted) entry->PanelResource=FString(inventoryResource);

    if (!liveAt(route.movie,route.movieIndex)) {
        route.movie=nullptr;
        route.movieIndex=-1;
        auto* movieClass=gameClass("GFxUI","GFxMovieInfo");
        const auto* property=movieClass ? static_cast<UProperty*>(fieldNamed(movieClass,"RawData","ArrayProperty")) : nullptr;
        if (!property || property->Offset!=offsetof(UGFxMovieInfo,RawData)
            || property->ElementSize<sizeof(TArray<unsigned char>)) return;
        auto* loaded=loadMovieResource(context,*movieClass,inventoryResource);
        if (!loaded || loaded->Class!=movieClass || !nameIs(loaded,"PCInventory")
            || !nameIs(loaded->Outer,"GUI_SF_EnhancedInventory")) return;
        auto& source=*static_cast<UGFxMovieInfo*>(loaded);
        struct DuplicateMovie { UObject* source; UObject* outer; UObject* result{}; };
        DuplicateMovie duplicate{&source,source.Outer};
        [[maybe_unused]] const char* issue="the separate resource could not be created";
        if (invoke(context,ancestor(context.Class,"Object"),"BioDuplicate",duplicate,&DuplicateMovie::result)
            && duplicate.result && duplicate.result!=&source && duplicate.result->Class==movieClass
            && duplicate.result->Outer==source.Outer) {
            auto& movie=*static_cast<UGFxMovieInfo*>(duplicate.result);
            FString path(L"GUI_SF_EnhancedInventory.");
            path.Append(movie.Name.ToString());
            issue="the separate resource had no distinct name or independent movie data";
            if (!path.Equals(inventoryResource,true) && movie.RawData.GetData()!=source.RawData.GetData()
                && installPreviewAction(movie.RawData)) {
                issue="the separate resource path did not resolve back to the prepared movie";
                if (loadMovieResource(context,*movieClass,path.Chars())==&movie && liveAt(&movie,movie.ObjectInternalInteger)) {
                    route.resource=static_cast<std::wstring>(path);
                    route.movie=&movie;
                    route.movieIndex=movie.ObjectInternalInteger;
#ifndef UDS_LE1_UNIVERSAL
                    writeLog(std::format("Prepared a separate Enhanced Inventory movie object {}.",route.movieIndex));
#endif
                }
            }
        }
        if (!route.movie) {
#ifndef UDS_LE1_UNIVERSAL
            static const char* lastIssue{};
            if (lastIssue!=issue) {
                writeLog(std::format("Separate inventory movie unavailable: {}.",issue));
                lastIssue=issue;
            }
#endif
            // Keep the existing preview path usable when the game rejects the alternate resource.
            previewMovieReady.store(installPreviewAction(source.RawData),std::memory_order_relaxed);
            return;
        }
    }
    entry->PanelResource=FString(route.resource.c_str());
    route.manager=static_cast<UBioSFManager*>(manager);
    route.managerIndex=manager->ObjectInternalInteger;
    previewMovieReady.store(true,std::memory_order_relaxed);
}

UBioItemSophisticated* copyItem(UObject& context, const UBioItemSophisticated& item, UClass& importer) {
    const auto* none=SFXName::GBioNamePools[0];
    if (!none || none->IsUnicode() || none->Index.Length!=4 || _strnicmp(none->AnsiName,"None",4)) return nullptr;
#pragma pack(push,4)
    struct ImportItem {
        int id;
        unsigned char level;
        unsigned char padding[3]{};
        SFXName package{};
        UObject* outer;
        int manufacturer;
        UObject* existing{};
        UBioItemSophisticated* result{};
    };
#pragma pack(pop)
    static_assert(offsetof(ImportItem,package)==0x8 && offsetof(ImportItem,result)==0x24);
    ImportItem params{item.m_nID,item.m_eSophistication,{},{},&context,item.m_manufacturer};
    if (!importer.ClassDefaultObject
        || !invoke(*importer.ClassDefaultObject,&importer,"LoadGameItem",params,&ImportItem::result)) return nullptr;
    auto* copy=params.result;
    if (!copy || copy==&item || copy->Class!=item.Class || copy->Outer!=&context
        || (copy->m_oAttributes && copy->m_oAttributes==item.m_oAttributes)
        || (copy->m_oGameProperties && copy->m_oGameProperties==item.m_oGameProperties)
        || (copy->m_oAppliedGameProperties && copy->m_oAppliedGameProperties==item.m_oAppliedGameProperties))
        return nullptr;
    return copy;
}

bool matchingSlots(const UBioItemXModdable& item, const UBioItemXModdable& copy) {
    if (item.m_slotSpecs.Count()!=copy.m_slotSpecs.Count() || item.m_slotSpecs.Count()>8
        || !item.m_slotSpecs.GetData() || !copy.m_slotSpecs.GetData()
        || item.m_slotSpecs.GetData()==copy.m_slotSpecs.GetData()) return false;
    for (unsigned i=0; i<item.m_slotSpecs.Count(); ++i) {
        const auto& from=item.m_slotSpecs.GetData()[i];
        const auto& to=copy.m_slotSpecs.GetData()[i];
        if (from.m_type!=to.m_type || from.m_xMods.Count()!=to.m_xMods.Count() || from.m_xMods.Count()>8
            || (from.m_xMods.Count() && (!from.m_xMods.GetData() || !to.m_xMods.GetData()
                                        || from.m_xMods.GetData()==to.m_xMods.GetData()))) return false;
        for (auto* mod : to.m_xMods)
            if (mod) return false;
    }
    return true;
}

bool independentEquipment(const UBioItemXModdable& item, const UBioItemXModdable& copy) {
    if (ancestor(item.Class,"BioItemWeaponRanged")) {
        constexpr int size=offsetof(UBioItemWeapon,m_pDamageAttributes)+sizeof(void*);
        if (item.Class->PropertySize<size) return false;
        const auto* damage=static_cast<const UBioItemWeapon&>(item).m_pDamageAttributes;
        return !damage || damage!=static_cast<const UBioItemWeapon&>(copy).m_pDamageAttributes;
    }
    if (ancestor(item.Class,"BioItemArmorShielded")) {
        constexpr int size=offsetof(UBioItemArmorShielded,m_pShieldAttributes)+sizeof(void*);
        if (item.Class->PropertySize<size) return false;
        const auto* shield=static_cast<const UBioItemArmorShielded&>(item).m_pShieldAttributes;
        return !shield || shield!=static_cast<const UBioItemArmorShielded&>(copy).m_pShieldAttributes;
    }
    if (ancestor(item.Class,"BioItemGrenade")) {
        constexpr int size=offsetof(UBioItemGrenade,m_pDamageAttributes)+sizeof(void*);
        if (item.Class->PropertySize<size) return false;
        const auto* damage=static_cast<const UBioItemGrenade&>(item).m_pDamageAttributes;
        return !damage || damage!=static_cast<const UBioItemGrenade&>(copy).m_pDamageAttributes;
    }
    return true;
}

UBioItemXModdable* simulateItem(UObject& context, UBioItemXModdable& equipped, UClass& importer,
                              unsigned replacing, UBioItemXMod* candidate, const char** issue=nullptr) {
    if (issue) *issue="item import failed";
    auto* copy=static_cast<UBioItemXModdable*>(copyItem(context,equipped,importer));
    if (!copy) return nullptr;
    if (issue) *issue="slot layout differed";
    if (!matchingSlots(equipped,*copy)) return nullptr;
    if (issue) *issue="equipment attributes were shared";
    if (!independentEquipment(equipped,*copy)) return nullptr;
    if (issue) *issue="upgrade import or install failed";
    auto* moddable=ancestor(copy->Class,"BioItemXModdable");
    unsigned flatSlot=0;
    for (unsigned spec=0; spec<equipped.m_slotSpecs.Count(); ++spec) {
        const auto& from=equipped.m_slotSpecs.GetData()[spec];
        for (unsigned index=0; index<from.m_xMods.Count(); ++index) {
            auto* accessory=++flatSlot==replacing ? candidate : from.m_xMods.GetData()[index];
            if (!accessory) continue;
            if (accessory->m_type!=from.m_type) return nullptr;
            struct InstallMod { UBioItemXMod* accessory; int index; int result{-1}; };
            auto* newAccessory=static_cast<UBioItemXMod*>(copyItem(context,*accessory,importer));
            if (!newAccessory) return nullptr;
            InstallMod args{newAccessory,static_cast<int>(index)};
            if (!invoke(*copy,moddable,"InstallXMod",args,&InstallMod::result)) return nullptr;
            const auto& now=copy->m_slotSpecs.GetData()[spec].m_xMods;
            if (index>=now.Count() || now.GetData()[index]!=newAccessory) return nullptr;
        }
    }
    if (replacing>flatSlot) return nullptr;
    if (issue) *issue=nullptr;
    return copy;
}

enum class EquipmentKind { None, Armor, Grenade, Weapon };
constexpr std::array<std::wstring_view,6> armorFields{L"prot",L"tech",L"sh",L"srr",L"srd",L"tox"};

EquipmentKind equipmentKind(const UObject& item) {
    if (ancestor(item.Class,"BioItemArmor")) return EquipmentKind::Armor;
    if (ancestor(item.Class,"BioItemGrenade")) return EquipmentKind::Grenade;
    return EquipmentKind::None;
}

std::wstring_view equipmentField(std::wstring_view record, std::wstring_view field) {
    const auto marker=std::format(L"{}=",field);
    auto start=record.starts_with(marker) ? 0 : record.rfind(std::format(L";{}",marker));
    if (start==record.npos) return {};
    if (record[start]==L';') ++start;
    start+=marker.size();
    return record.substr(start,record.find(L';',start)-start);
}

std::span<const std::wstring_view> equipmentKeys(EquipmentKind kind) {
    static constexpr std::array<std::wstring_view,3> grenade{L"dmg",L"imp",L"rad"};
    return kind==EquipmentKind::Armor
        ? std::span<const std::wstring_view>{armorFields} : std::span<const std::wstring_view>{grenade};
}

std::wstring equipmentFields(std::wstring_view record, EquipmentKind kind, std::wstring_view prefix={}) {
    std::wstring out;
    for (const auto field : equipmentKeys(kind)) {
        const auto number=equipmentField(record,field);
        if (number.empty()) {
            if (kind==EquipmentKind::Armor && (field==L"sh" || field==L"srr" || field==L"srd" || field==L"tox")) continue;
            return {};
        }
        if (number.find_first_not_of(L"0123456789.+-")!=number.npos) return {};
        out+=std::format(L";{}{}={}",prefix,field,number);
    }
    return out;
}

thread_local bool describingEquipment{};

std::wstring readEquipment(UObject& context, const UStruct& feed, UBioItemXModdable& item, EquipmentKind kind) {
    struct DescribeGuard {
        DescribeGuard() { describingEquipment=true; }
        ~DescribeGuard() { describingEquipment=false; }
    } describeGuard;
    // This makes the inventory use its own stat reader without constructing a mod-free BaseItem.
    DescribeItem params{&item,&item,{}};
    if (!invoke(context,&feed,"Describe",params,&DescribeItem::result)) return {};
    const auto record=static_cast<std::wstring_view>(params.result);
    const auto expected=kind==EquipmentKind::Armor ? L"k=a;" : L"k=g;";
    return record.starts_with(expected) ? equipmentFields(record,kind) : std::wstring{};
}

constexpr unsigned char staticProperty=0;
constexpr unsigned char timedProperty=1;
constexpr unsigned char weaponImpact=2;
constexpr unsigned char baseAspect=0;
constexpr unsigned char modifierAspect=1;
constexpr unsigned char additiveEffect=0;
constexpr unsigned char fractionalEffect=1;
constexpr unsigned char layerEffect=2;
constexpr unsigned char overrideEffect=3;
constexpr unsigned char pawnAttribute=0;
constexpr unsigned char weaponAttribute=5;
constexpr unsigned char armorAttribute=6;
constexpr unsigned char shieldAttribute=9;
constexpr unsigned char damageAttribute=10;
constexpr unsigned char armorSlot=1;

template<class Value>
bool readableArray(const TArray<Value>& array, unsigned limit) {
    return array.Count()<=limit && (array.GetData() || !array.Count());
}

bool hasImpactEvent(const UBioGameProperty& property) {
    const auto* events=property.m_oGamePropertyEvents;
    if (!events || !ancestor(events->Class,"BioGamePropertyEventSet") || !readableArray(events->m_aEvents,8)) return false;
    for (const auto event : events->m_aEvents)
        if (event==weaponImpact) return true;
    return false;
}

bool targetsArmorWearer(const UBioGameProperty& property) {
    const auto& conditions=property.m_aPropConditionals;
    if (conditions.Count()!=2 || !conditions.GetData()) return false;
    bool pawn=false;
    bool attached=false;
    for (const auto* condition : conditions) {
        if (condition && nameIs(condition->Class,"BioGamePropertyConditionalIsPawn")) {
            pawn=true;
        } else if (condition && nameIs(condition->Class,"BioGamePropertyConditionalXModInstalledInEquipment")) {
            attached=static_cast<const UBioGamePropertyConditionalXModInstalledInEquipment*>(condition)->m_eSlot==armorSlot;
        }
    }
    return pawn && attached;
}

bool targetsInstalledItem(const UBioGameProperty& property) {
    const auto& conditions=property.m_aPropConditionals;
    if (conditions.Count()!=2 || !conditions.GetData()) return false;
    bool item=false;
    bool installed=false;
    for (const auto* condition : conditions) {
        if (condition && nameIs(condition->Class,"BioGamePropertyConditionalIsItem")) item=true;
        if (condition && nameIs(condition->Class,"BioGamePropertyConditionalXModInstalled")) installed=true;
    }
    return item && installed;
}

std::optional<double> armorLayer(const UBioItemXMod* upgrade, std::string_view attribute) {
    const auto* properties=upgrade ? upgrade->m_oGameProperties : nullptr;
    if (!properties) return 1.;
    if (!readableArray(properties->m_aGameProperties,64)) return {};
    double layer=1.;
    for (const auto* property : properties->m_aGameProperties) {
        if (!property || !readableArray(property->m_aGameEffects,64)) return {};
        for (const auto* effect : property->m_aGameEffects) {
            if (!effect || !ancestor(effect->Class,"BioGameEffectAttribute")) continue;
            const auto* candidate=static_cast<const UBioGameEffectAttribute*>(effect);
            if (candidate->m_type!=armorAttribute || !nameIs(candidate->m_attributeName,attribute)) continue;
            if (!nameIs(effect->Class,"BioGameEffectAttributeFloat") || property->m_ePropertyType!=staticProperty
                || property->m_bTicked || property->m_nGamePropertyGroup!=-1 || !targetsInstalledItem(*property)) return {};
            const auto* modifier=static_cast<const UBioGameEffectAttributeFloat*>(effect);
            if (modifier->m_aspect!=modifierAspect || modifier->m_modifier!=layerEffect
                || !std::isfinite(modifier->m_value) || modifier->m_value<=0.f || modifier->m_value>1.f) return {};
            layer*=modifier->m_value;
        }
    }
    return layer>0. ? std::optional<double>{layer} : std::nullopt;
}

double fraction(std::wstring_view value) {
    std::array<char,32> buffer;
    if (value.empty() || value.size()>=buffer.size()) return 0.;
    for (unsigned i=0; i<value.size(); ++i) buffer[i]=static_cast<char>(value[i]);
    double result{};
    const auto end=buffer.data()+value.size();
    const auto parsed=std::from_chars(buffer.data(),end,result);
    return parsed.ec==std::errc{} && parsed.ptr==end && result>0. && result<=1. ? result : 0.;
}

std::optional<double> projectArmorLayer(std::wstring_view worn, std::wstring_view detached,
                                       std::wstring_view candidate, std::string_view attribute,
                                       const UBioItemXMod* installed, const UBioItemXMod* selected) {
    const auto live=fraction(worn);
    const auto before=fraction(detached);
    const auto after=fraction(candidate);
    if (live<=0. || live>=before || after<=0.) return {};
    const auto oldLayer=armorLayer(installed,attribute);
    const auto newLayer=armorLayer(selected,attribute);
    if (!oldLayer || !newLayer) return {};
    const auto ratio=*newLayer / *oldLayer;
    const auto predicted=live*ratio;
    // The detached game reads must reproduce the effect ratio before we keep the
    // wearer's observed resistance multiplier. Reject clamped or unknown transitions.
    if (std::abs(before*ratio-after)>0.00015 || predicted<=0. || predicted>1.) return {};
    return predicted;
}

std::wstring armorComparison(std::wstring_view worn, std::wstring_view detached, std::wstring_view candidate,
                             const UBioItemXMod* installed, const UBioItemXMod* selected) {
    std::wstring out;
    for (const auto field : armorFields) {
        const auto current=equipmentField(worn,field);
        const auto before=equipmentField(detached,field);
        const auto next=equipmentField(candidate,field);
        if (current.empty() || before.empty() || next.empty()) continue;
        if (current==before) {
            out+=std::format(L";{}={}",field,next);
        } else if (field==L"prot" || field==L"tech") {
            const auto attribute=field==L"prot" ? "m_ResistanceDamage" : "m_ResistanceTech";
            if (const auto predicted=projectArmorLayer(current,before,next,attribute,installed,selected))
                out+=std::format(L";{}={:.6f}",field,*predicted);
        }
    }
    return out;
}

enum class EffectDisplay { Percent, Reduction };
struct AttachmentStat {
    const wchar_t* key;
    const char* attribute;
    unsigned char type, modifier;
    EquipmentKind kind;
    EffectDisplay display;
};
constexpr std::array attachmentStats{
    AttachmentStat{L"udsSynth", "m_pInorganicDamageFactor", damageAttribute, fractionalEffect, EquipmentKind::None, EffectDisplay::Percent},
    AttachmentStat{L"udsOrganic", "m_pOrganicDamageFactor", damageAttribute, fractionalEffect, EquipmentKind::None, EffectDisplay::Percent},
    AttachmentStat{L"udsBypass", "m_pPhasicFactor", damageAttribute, additiveEffect, EquipmentKind::None, EffectDisplay::Percent},
    AttachmentStat{L"udsImpulse", "m_ShotPhysicsImpulse", weaponAttribute, fractionalEffect, EquipmentKind::Weapon, EffectDisplay::Percent},
    AttachmentStat{L"udsStab", "m_StabilityMax", pawnAttribute, additiveEffect, EquipmentKind::Weapon, EffectDisplay::Percent},
    AttachmentStat{L"udsMobile", "m_StabilityMovementPenalty", armorAttribute, additiveEffect, EquipmentKind::Armor, EffectDisplay::Percent},
    AttachmentStat{L"udsBiotic", "m_ResistanceBiotic", pawnAttribute, layerEffect, EquipmentKind::Armor, EffectDisplay::Reduction},
    AttachmentStat{L"udsPhysics", "m_PhysicsResistance", pawnAttribute, layerEffect, EquipmentKind::Armor, EffectDisplay::Reduction},
    AttachmentStat{L"udsCooldown", "m_PowerCooldownMultiplier", pawnAttribute, layerEffect, EquipmentKind::Armor, EffectDisplay::Reduction},
};

struct AttachmentEffects {
    std::array<double,attachmentStats.size()> stats{};
    double recoilFraction{};
    double recoilLayer{1.};
    double smash{};
    std::optional<float> blastRadius;
    std::optional<int> scanner;
    bool conflictingBlast{};
    bool conflictingScanner{};
    int thorianCharge{};
    int hazard{};
    float healPerSecond{};
    float toxicDamage{};
    float damagePerTick{};
    float tickInterval{};
    float damageDuration{};
    float stabilityFactor{1.f};
    float stabilityDuration{};
    float targetCooldown{};
    float targetCooldownDuration{};
    bool shieldDelay{};
    bool toxicResistance{};
    bool repeatedDamage{};
    bool repeatedStability{};

    AttachmentEffects() {
        for (unsigned i=0; i<attachmentStats.size(); ++i)
            if (attachmentStats[i].display==EffectDisplay::Reduction) stats[i]=1.;
    }
};

void readFloatEffect(const UBioGameProperty& property, const UBioGameEffectAttributeFloat& effect,
                     EquipmentKind kind, bool hit, AttachmentEffects& values) {
    if (!std::isfinite(effect.m_value)) return;
    const auto& attribute=effect.m_attributeName;
    if (kind==EquipmentKind::Weapon && property.m_ePropertyType==staticProperty
        && effect.m_aspect==baseAspect && effect.m_type==weaponAttribute
        && nameIs(attribute,"m_fExplosionRadius") && effect.m_value>0.f) {
        values.conflictingBlast|=values.blastRadius && *values.blastRadius!=effect.m_value;
        values.blastRadius=effect.m_value;
    }
    if (effect.m_aspect!=modifierAspect) return;
    if (property.m_ePropertyType==staticProperty && !property.m_bTicked) {
        for (unsigned i=0; i<attachmentStats.size(); ++i) {
            const auto& stat=attachmentStats[i];
            const bool applies=stat.kind==kind || (stat.kind==EquipmentKind::None
                && (kind==EquipmentKind::Weapon || kind==EquipmentKind::Grenade));
            if (!applies || stat.type!=effect.m_type || stat.modifier!=effect.m_modifier
                || !nameIs(attribute,stat.attribute)) continue;
            if (stat.display==EffectDisplay::Reduction) {
                if (effect.m_value>=0.f) values.stats[i]*=effect.m_value;
            } else {
                values.stats[i]+=effect.m_value;
            }
            return;
        }
        if (kind==EquipmentKind::Weapon && effect.m_type==weaponAttribute && nameIs(attribute,"m_Kickback")) {
            if (effect.m_modifier==fractionalEffect) values.recoilFraction+=effect.m_value;
            if (effect.m_modifier==layerEffect && effect.m_value>=0.f) values.recoilLayer*=effect.m_value;
        }
    }
    if (kind==EquipmentKind::Armor && property.m_ePropertyType==staticProperty) {
        if (effect.m_type==pawnAttribute && effect.m_modifier==additiveEffect && nameIs(attribute,"m_HealthRegenRate")
            && targetsArmorWearer(property))
            values.healPerSecond+=effect.m_value;
        else if (effect.m_type==shieldAttribute && nameIs(attribute,"m_ShieldRegenDelay"))
            values.shieldDelay=true;
        else if (effect.m_type==armorAttribute && nameIs(attribute,"m_ResistanceToxic"))
            values.toxicResistance=true;
    } else if (kind==EquipmentKind::Grenade || kind==EquipmentKind::Weapon) {
        if (property.m_ePropertyType==staticProperty && effect.m_type==damageAttribute
            && effect.m_modifier==additiveEffect && nameIs(attribute,"m_pToxicFactor")) {
            values.toxicDamage+=effect.m_value;
        } else if (hit && effect.m_type==pawnAttribute && effect.m_modifier==layerEffect
                   && nameIs(attribute,"m_StabilityMax") && effect.m_value>0.f && effect.m_value<1.f) {
            values.repeatedStability|=values.stabilityDuration>0.f;
            values.stabilityFactor=effect.m_value;
            values.stabilityDuration=property.m_fDuration;
        } else if (hit && effect.m_type==pawnAttribute && effect.m_modifier==fractionalEffect
                   && nameIs(attribute,"m_PowerCooldownMultiplier")
                   && effect.m_value>0.f && values.targetCooldownDuration==0.f) {
            values.targetCooldown=effect.m_value;
            values.targetCooldownDuration=property.m_fDuration;
        }
    }
}

void readAttachmentEffects(const UBioItemXMod& upgrade, EquipmentKind kind, AttachmentEffects& values) {
    const auto* container=upgrade.m_oGameProperties;
    if (!container || !readableArray(container->m_aGameProperties,64)) return;
    std::array<std::optional<float>,4> smash{};
    static constexpr std::array meleePowers{"Pistol_Whip","Rifle_Butt","KRO_Pistol_Whip","KRO_Rifle_Butt"};
    for (const auto* property : container->m_aGameProperties) {
        if (!property || !readableArray(property->m_aGameEffects,64)) continue;
        const bool hit=property->m_ePropertyType==timedProperty && std::isfinite(property->m_fDuration)
            && property->m_fDuration>0.f && hasImpactEvent(*property);
        for (const auto* effect : property->m_aGameEffects) {
            if (!effect) continue;
            if (nameIs(effect->Class,"BioGameEffectAttributeFloat")) {
                readFloatEffect(*property,*static_cast<const UBioGameEffectAttributeFloat*>(effect),kind,hit,values);
            } else if ((kind==EquipmentKind::Grenade || kind==EquipmentKind::Weapon) && hit && property->m_bTicked
                       && !property->m_bApplyOnCreation && std::isfinite(property->m_fTickInterval)
                       && property->m_fTickInterval>0.f && nameIs(effect->Class,"BioGameEffectTakeDamage")) {
                const auto damage=static_cast<const UBioGameEffectTakeDamage*>(effect)->m_fDamage;
                if (!std::isfinite(damage) || damage<=0.f) continue;
                values.repeatedDamage|=values.damagePerTick>0.f;
                values.damagePerTick=damage;
                values.tickInterval=property->m_fTickInterval;
                values.damageDuration=property->m_fDuration;
            } else if (property->m_ePropertyType==staticProperty
                       && nameIs(effect->Class,"BioGameEffectAttributeInt")) {
                const auto& modifier=*static_cast<const UBioGameEffectAttributeInt*>(effect);
                if (modifier.m_aspect!=modifierAspect || modifier.m_value<0 || modifier.m_value>100) continue;
                if (kind==EquipmentKind::Armor && modifier.m_type==pawnAttribute
                    && modifier.m_modifier==additiveEffect && nameIs(modifier.m_attributeName,"m_HazardLevel"))
                    values.hazard+=modifier.m_value;
                else if (kind==EquipmentKind::Weapon && modifier.m_type==pawnAttribute
                         && modifier.m_modifier==overrideEffect && nameIs(modifier.m_attributeName,"m_ScanLevel")) {
                    values.conflictingScanner|=values.scanner && *values.scanner!=modifier.m_value;
                    values.scanner=modifier.m_value;
                } else if (kind==EquipmentKind::Grenade && modifier.m_type==damageAttribute
                           && modifier.m_modifier==overrideEffect && nameIs(modifier.m_attributeName,"m_pAntiThorianCount")) {
                    values.thorianCharge=modifier.m_value;
                }
            } else if (kind==EquipmentKind::Armor && property->m_ePropertyType==staticProperty
                       && nameIs(effect->Class,"BioGameEffectPowerParameter")) {
                const auto& power=*static_cast<const UBioGameEffectPowerParameter*>(effect);
                if (power.m_aspect!=modifierAspect || power.m_modifier!=fractionalEffect
                    || !std::isfinite(power.m_value) || !nameIs(power.m_attributeName,"m_Damage")) continue;
                for (unsigned i=0; i<meleePowers.size(); ++i)
                    if (nameIs(power.m_powerName,meleePowers[i])) smash[i]=smash[i].value_or(0.f)+power.m_value;
            }
        }
    }
    if (smash.front() && std::all_of(smash.begin(),smash.end(),[&](auto value){ return value==smash.front(); }))
        values.smash+=*smash.front();
}

std::wstring equipmentEffects(const UBioItemXModdable& item, EquipmentKind kind,
                             unsigned replacing=0, const UBioItemXMod* choice=nullptr) {
    AttachmentEffects values;
    unsigned flatSlot=0;
    if (!readableArray(item.m_slotSpecs,8)) return {};
    for (const auto& spec : item.m_slotSpecs) {
        if (!readableArray(spec.m_xMods,8)) return {};
        for (const auto* installed : spec.m_xMods) {
            const auto* upgrade=++flatSlot==replacing ? choice : installed;
            if (upgrade && upgrade->m_type==spec.m_type && ancestor(upgrade->Class,"BioItemXMod"))
                readAttachmentEffects(*upgrade,kind,values);
        }
    }
    std::wstring result;
    for (unsigned i=0; i<attachmentStats.size(); ++i) {
        const auto& stat=attachmentStats[i];
        double value=values.stats[i];
        if (stat.display==EffectDisplay::Reduction) value=1.-value;
        value*=100.;
        if (std::isfinite(value) && std::abs(value)>=0.005)
            result+=std::format(L";{}={:.3f}",stat.key,value);
    }
    const double recoil=100.*((1.+values.recoilFraction)*values.recoilLayer-1.);
    if (std::isfinite(recoil) && std::abs(recoil)>=0.005) result+=std::format(L";udsRecoil={:.3f}",recoil);
    if (values.hazard) result+=std::format(L";udsHazard={}",values.hazard);
    if (values.smash!=0. && std::isfinite(values.smash)) result+=std::format(L";udsSmash={:.3f}",values.smash*100.);
    if (values.blastRadius && !values.conflictingBlast) result+=std::format(L";udsBlast={:.3f}",*values.blastRadius/100.);
    if (values.scanner && !values.conflictingScanner) result+=std::format(L";udsScanner={}",*values.scanner);
    if (values.thorianCharge) result+=std::format(L";udsThorian={}",values.thorianCharge);
    if (values.shieldDelay) result+=L";udsDelay=1";
    if (values.toxicResistance) result+=L";udsResist=1";
    if (values.healPerSecond!=0.f) result+=std::format(L";udsHeal={:.3f}",values.healPerSecond);
    if (values.toxicDamage!=0.f) result+=std::format(L";udsToxic={:.3f}",values.toxicDamage*100);
    if (values.damagePerTick>0.f && !values.repeatedDamage) {
        result+=std::format(L";udsDot={:.3f};udsTick={:.3f};udsDotTime={:.3f}",
            values.damagePerTick,values.tickInterval,values.damageDuration);
    }
    if (values.stabilityDuration>0.f && !values.repeatedStability) {
        result+=std::format(L";udsStability={:.3f};udsStabilityTime={:.3f}",
            (1.f-values.stabilityFactor)*100,values.stabilityDuration);
    }
    if (values.targetCooldownDuration>0.f) {
        result+=std::format(L";udsTargetCooldown={:.3f};udsTargetCooldownTime={:.3f}",
            values.targetCooldown*100,values.targetCooldownDuration);
    }
    return result;
}

#ifndef UDS_LE1_UNIVERSAL
std::string debugFields(std::wstring_view fields) {
    std::string result;
    result.reserve(fields.size());
    for (const auto field : fields) result.push_back(field<128 ? static_cast<char>(field) : '?');
    return result;
}
#endif

void updateEquipment(const FFrame& frame, UObject& context, FString& result) {
    if (describingEquipment || !previewMovieReady.load(std::memory_order_relaxed)
        || !stringResult(frame,result) || !frame.Node->Outer) return;
    const auto record=static_cast<std::wstring_view>(result);
    const auto kind=record.starts_with(L"k=a;") ? EquipmentKind::Armor
        : record.starts_with(L"k=g;") ? EquipmentKind::Grenade
        : record.starts_with(L"k=w;") ? EquipmentKind::Weapon : EquipmentKind::None;
    if (kind==EquipmentKind::None || !hasAttachment(record)) return;
    auto* item=localObject(frame,"Item");
    if (!item || (kind==EquipmentKind::Weapon ? !ancestor(item->Class,"BioItemWeaponRanged")
                                             : equipmentKind(*item)!=kind)) return;
    auto& equipment=*static_cast<UBioItemXModdable*>(item);
    auto extra=equipmentEffects(equipment,kind);
    if (kind==EquipmentKind::Weapon) {
        if (!extra.empty()) result.Append(extra.c_str());
        return;
    }
    const auto effective=readEquipment(context,*static_cast<UStruct*>(frame.Node->Outer),equipment,kind);
    const auto original=equipmentFields(record,kind);
#ifndef UDS_LE1_UNIVERSAL
    if (kind==EquipmentKind::Armor) {
        static unsigned remaining=10;
        static std::string previous;
        if (remaining) {
            auto line=std::format("Armor {} with upgrades: base [{}], live [{}], extra [{}].",equipment.m_nID,
                debugFields(original),debugFields(effective),debugFields(extra));
            if (line!=previous) {
                writeLog(line);
                previous=std::move(line);
                --remaining;
            }
        }
    }
#endif
    if (!effective.empty() && !original.empty() && effective!=original) {
        // Keep the mod-free armor values available for the manufacturer's own comparison.
        if (kind==EquipmentKind::Armor) extra+=equipmentFields(record,kind,L"udsBase_");
        extra+=effective;
    }
    if (!extra.empty()) result.Append(extra.c_str());
}

struct PreviewBatch {
    UClass* importer{};
    UBioItemXModdable* item{};
    StatsLink weapon;
    uds::le1::WeaponReadings liveWeapon{};
    std::optional<EffectiveWeaponStats> liveWeaponStats;
    uds::le1::WeaponReadings detachedWeapon{};
    std::optional<EffectiveWeaponStats> detachedWeaponStats;
    bool detachedComparison{};
    unsigned trials{};
    unsigned previews{};
    std::string_view category;
    std::wstring registeredEffects;
    std::wstring view;
    std::wstring equippedFields;
    std::wstring detachedFields;
};
thread_local PreviewBatch* previewBatch{};

template<class T>
struct ScopedRequest {
    T*& target;
    T* prior;
    ScopedRequest(T*& current, T& next) : target(current), prior(current) { target=&next; }
    ~ScopedRequest() { target=prior; }
};

const UBioItemXMod* equippedUpgrade(const UBioItemXModdable& item, unsigned slot) {
    if (!slot || !readableArray(item.m_slotSpecs,8)) return nullptr;
    for (const auto& spec : item.m_slotSpecs) {
        if (!readableArray(spec.m_xMods,8)) return nullptr;
        if (slot<=spec.m_xMods.Count()) return spec.m_xMods.GetData()[slot-1];
        slot-=spec.m_xMods.Count();
    }
    return nullptr;
}

bool equivalentUpgrade(const UBioItemXMod* installed, const UBioItemXMod* choice) {
    return installed && choice && installed->Class==choice->Class && installed->m_type==choice->m_type
        && installed->m_nID==choice->m_nID && installed->m_manufacturer==choice->m_manufacturer
        && installed->m_eSophistication==choice->m_eSophistication;
}

void preparePreview(UObject& context, const UStruct& feed, UBioItemXModdable& item, bool weapon, EquipmentKind kind,
                    PreviewBatch& batch) {
    batch.item=&item;
    batch.weapon={};
    batch.liveWeaponStats.reset();
    batch.detachedWeaponStats.reset();
    batch.equippedFields.clear();
    batch.detachedFields.clear();
    batch.registeredEffects.clear();
    batch.view.clear();
    batch.detachedComparison=false;
    batch.category=weapon ? "weapon" : kind==EquipmentKind::Armor ? "armor" : "grenade";
    if (const auto* handler=context.Outer; handler && ancestor(handler->Class,"BioSFHandler_Inventory")) {
        constexpr int size=offsetof(UBioSFHandler_Inventory,m_eCurrentSlot)+sizeof(unsigned char);
        if (handler->Class->PropertySize>=size) {
            const auto& inventory=*static_cast<const UBioSFHandler_Inventory*>(handler);
            batch.view=std::format(L";udsView={}/{}",inventory.m_nCurrentSquadMember,
                static_cast<unsigned>(inventory.m_eCurrentSlot));
        }
    }
    if (weapon) {
        batch.weapon.item=static_cast<UBioItemWeaponRanged*>(&item);
        ScopedRequest request(requestedWeapon,batch.weapon);
        DescribeItem args{&item,&item,{}};
        invoke(context,&feed,"Describe",args,&DescribeItem::result);
    }
#ifndef UDS_LE1_UNIVERSAL
    static unsigned remaining=60;
#endif
    const auto report=[&]([[maybe_unused]] const char* message) {
#ifndef UDS_LE1_UNIVERSAL
        if (remaining) {
            --remaining;
            writeLog(std::format("{} item {} manufacturer {}: {}.",batch.category,item.m_nID,item.m_manufacturer,message));
        }
#endif
    };
    batch.registeredEffects=equipmentEffects(item,kind);
    if (weapon && !batch.weapon.stats) {
        report("no weapon stats binding in this inventory view");
        return;
    }
    if (weapon) {
        auto& link=batch.weapon;
        batch.liveWeapon=readWeapon(*link.stats,*link.item,*link.baseClass);
        batch.liveWeaponStats=calculate(*link.stats,*link.item,*link.baseClass,batch.liveWeapon);
    } else {
        batch.equippedFields=readEquipment(context,feed,item,kind);
    }
    const char* issue{};
    auto* copy=simulateItem(context,item,*batch.importer,0,nullptr,&issue);
    if (!copy) {
        report(issue ? issue : "could not reproduce the installed upgrades");
        return;
    }
    if (!weapon) {
        batch.detachedFields=readEquipment(context,feed,*copy,kind);
        if (batch.detachedFields.empty()) report("the detached item supplied no comparable values");
        return;
    }
    auto& binding=batch.weapon;
    auto& stats=*binding.stats;
    auto& detachedItem=*static_cast<UBioItemWeaponRanged*>(copy);
    const auto current=batch.liveWeapon;
    batch.detachedWeapon=readWeapon(stats,detachedItem,*binding.baseClass);
    const auto [damage,rpm,heat]=batch.detachedWeapon;
    batch.detachedWeaponStats=calculate(stats,detachedItem,*binding.baseClass,batch.detachedWeapon);
    if (!batch.detachedWeaponStats) {
        report("the detached weapon supplied no comparable values");
        return;
    }
    const auto& currentStats=batch.liveWeaponStats;
    const auto same=[](double a,double b,double tolerance) {
        return (std::isnan(a) && std::isnan(b)) || std::abs(a-b)<tolerance;
    };
    batch.detachedComparison=!currentStats || !same(current.damage,damage,0.001)
        || !same(current.rpm,rpm,0.001) || !same(current.heat,heat,0.000001)
        || !same(currentStats->burst,batch.detachedWeaponStats->burst,0.05)
        || !same(currentStats->sustained,batch.detachedWeaponStats->sustained,0.05)
        || !same(currentStats->accuracy,batch.detachedWeaponStats->accuracy,0.05);
#ifndef UDS_LE1_UNIVERSAL
    if (batch.detachedComparison && remaining) {
        --remaining;
        writeLog(std::format("Weapon item {} manufacturer {}: comparing detached loadouts; live [{:.3f}, {:.3f}, {:.6f}], "
            "detached [{:.3f}, {:.3f}, {:.6f}].",item.m_nID,item.m_manufacturer,current.damage,current.rpm,
            current.heat,damage,rpm,heat));
    }
#endif
}

void finishPreview(PreviewBatch& batch, FString& result) {
    const auto& item=*batch.item;
    wchar_t kind=batch.category=="weapon" ? L'w' : batch.category=="armor" ? L'a' : L'g';
    result.Append(std::format(L";udsp=1;udsKind={};udsItem={}/{}/{}{}",kind,item.m_nID,item.m_manufacturer,
        static_cast<unsigned>(item.m_eSophistication),batch.view).c_str());
    std::wstring_view effects=batch.registeredEffects;
    while (!effects.empty()) {
        effects.remove_prefix(1);
        const auto end=effects.find(L';');
        result.Append(std::format(L";udsRef_{}",effects.substr(0,end)).c_str());
        effects=end==effects.npos ? std::wstring_view{} : effects.substr(end);
    }
    ++batch.previews;
}

void previewWeapon(UObject& context, unsigned slot, UBioItemXMod* choice, PreviewBatch& batch, FString& result) {
    const auto& link=batch.weapon;
    bool hasComparison=false;
    if (batch.detachedWeaponStats && liveAt(link.stats,link.statsIndex)) {
        auto* candidate=static_cast<UBioItemWeaponRanged*>(simulateItem(context,*link.item,*batch.importer,slot,choice));
        if (candidate) {
            auto& stats=*link.stats;
            const auto weapon=readWeapon(stats,*candidate,*link.baseClass);
            if (const auto values=calculate(stats,*candidate,*link.baseClass,weapon)) {
                appendStats(result,weapon,*values);
                hasComparison=true;
            }
        }
    }
    const auto extra=equipmentEffects(*batch.item,EquipmentKind::Weapon,slot,choice);
    if (!hasComparison && extra==batch.registeredEffects) return;
    if (hasComparison && batch.detachedComparison) {
        appendStats(result,batch.detachedWeapon,*batch.detachedWeaponStats,L"udsRef_");
        result.Append(L";udsDetached=1");
    } else if (batch.liveWeaponStats) {
        appendStats(result,batch.liveWeapon,*batch.liveWeaponStats,L"udsRef_");
    }
    if (link.stats && liveAt(link.stats,link.statsIndex)) {
        const auto& stats=*link.stats;
        result.Append(std::format(L";udsRef_t={};udsRef_pel={};udsRef_aim={:.3f}",
            static_cast<unsigned>(link.item->m_eWeaponRangedType),std::max(1u,stats.PelletSpread.Count()),stats.AimError.X).c_str());
    }
    result.Append(extra.c_str());
    finishPreview(batch,result);
}

void previewEquipment(UObject& context, const UStruct& feed, UBioItemXModdable& equipped,
                      EquipmentKind kind, unsigned slot, UBioItemXMod* choice, PreviewBatch& batch, FString& result) {
    std::wstring values;
    bool detachedComparison=false;
    if (!batch.detachedFields.empty()) {
        if (auto* candidate=simulateItem(context,equipped,*batch.importer,slot,choice)) {
            values=readEquipment(context,feed,*candidate,kind);
            if (!values.empty() && batch.equippedFields!=batch.detachedFields) {
                const auto projected=kind==EquipmentKind::Armor
                    ? armorComparison(batch.equippedFields,batch.detachedFields,values,equippedUpgrade(equipped,slot),choice)
                    : std::wstring{};
                bool projectedChanges=!projected.empty();
                for (const auto field : equipmentKeys(kind)) {
                    if (equipmentField(batch.detachedFields,field)!=equipmentField(values,field)
                        && equipmentField(projected,field).empty()) projectedChanges=false;
                }
                if (projectedChanges) {
                    values=projected;
                } else {
                    detachedComparison=true;
                    values+=L";udsDetached=1";
                }
            }
        }
    }
    const auto extra=equipmentEffects(equipped,kind,slot,choice);
    if (values.empty() && extra==batch.registeredEffects) return;
    values+=equipmentFields(detachedComparison ? batch.detachedFields : batch.equippedFields,kind,L"udsRef_");
    result.Append((values+extra).c_str());
    finishPreview(batch,result);
}

void previewMod(const FFrame& frame, UObject& context, FString& result) {
    if (!previewBatch || !stringResult(frame,result) || !frame.Node->Outer) return;
    const auto record=static_cast<std::wstring_view>(result);
    if (!record.ends_with(L";on=0")) return;
    auto* rawItem=localObject(frame,"Moddable");
    const auto slot=localInt(frame,"SlotNumber");
    if (!rawItem || !slot || *slot<1 || !liveAt(rawItem,rawItem->ObjectInternalInteger)) return;
    const bool weapon=ancestor(rawItem->Class,"BioItemWeaponRanged")!=nullptr;
    const auto kind=weapon ? EquipmentKind::Weapon : equipmentKind(*rawItem);
    if (!weapon && kind==EquipmentKind::None) return;
    auto* choice=static_cast<UBioItemXMod*>(localObject(frame,"Choice"));
    if (choice && !ancestor(choice->Class,"BioItemXMod")) return;
    auto& item=*static_cast<UBioItemXModdable*>(rawItem);
    const auto upgradeSlot=static_cast<unsigned>(*slot);
    // An identical replacement leaves the equipped card on its live readings.
    if (equivalentUpgrade(equippedUpgrade(item,upgradeSlot),choice)) return;
    auto& batch=*previewBatch;
    if (++batch.trials>128) return;
    if (!batch.importer) batch.importer=gameClass("SFXGame","BioItemImporter");
    if (!batch.importer) return;
    const auto& feed=*static_cast<UStruct*>(frame.Node->Outer);
    if (batch.item!=&item) preparePreview(context,feed,item,weapon,kind,batch);
    if (weapon) {
        previewWeapon(context,upgradeSlot,choice,batch,result);
    } else {
        previewEquipment(context,feed,item,kind,upgradeSlot,choice,batch,result);
    }
}

#ifdef UDS_LE1_PREVIEW_DIAGNOSTIC
void tracePreviewPanel(const FFrame& frame) {
    auto* handler=localObject(frame,"Handler");
    if (!handler || !ancestor(handler->Class,"BioSFHandler_PCInventory")
        || !liveAt(handler,handler->ObjectInternalInteger)) return;
    constexpr int size=offsetof(UBioSFHandler,oPanel)+sizeof(void*);
    if (handler->Class->PropertySize<size) return;
    auto* panel=static_cast<UBioSFHandler*>(handler)->oPanel;
    if (!panel || !liveAt(panel,panel->ObjectInternalInteger)) return;
    const auto* panelClass=ancestor(panel->Class,"BioSFPanel");
    if (!panelClass || !GMalloc || !*GMalloc) return;

    static int panelIndex=-1;
    static uintptr_t panelAddress{};
    static ULONGLONG nextPoll{};
    static unsigned lastSequence{};
    static unsigned emptyReads{};
    static unsigned remaining=700;
    const auto address=reinterpret_cast<uintptr_t>(panel);
    if (panelIndex!=panel->ObjectInternalInteger || panelAddress!=address) {
        panelIndex=panel->ObjectInternalInteger;
        panelAddress=address;
        nextPoll=0;
        lastSequence=0;
        emptyReads=0;
        constexpr int movieRefEnd=offsetof(UBioSFPanel,MovieRef)+sizeof(void*);
        const auto* movie=panel->Class->PropertySize>=movieRefEnd ? panel->MovieRef : nullptr;
        if (movie && liveAt(movie,movie->ObjectInternalInteger)) {
            FString path;
            LESDK::AppendObjectFullPath(movie,path);
            writeLog(std::format("UI panel {} opened movie {} (object {}).",panelIndex,
                debugFields(static_cast<std::wstring_view>(path)),movie->ObjectInternalInteger));
        } else {
            writeLog(std::format("UI panel {} opened without a live movie reference.",panelIndex));
        }
    }
    const auto now=GetTickCount64();
    if (!remaining || now<nextPoll) return;
    nextPoll=now+100;

    struct GetVariable { FString path; FString value; };
    static_assert(offsetof(GetVariable,value)==0x10);
    GetVariable args{FString(L"_root.udsPreviewTrace"),{}};
    if (!invoke(*panel,panelClass,"GetVariableString",args,&GetVariable::value)) {
        if (!emptyReads++) writeLog("UI trace could not bind BioSFPanel.GetVariableString.");
        return;
    }
    if (!args.value.Length() || args.value.Length()>8192) {
        if (++emptyReads==10)
            writeLog(std::format("UI panel {} did not expose preview events after 10 polls.",panelIndex));
        return;
    }
    emptyReads=0;
    const auto capture=debugFields(static_cast<std::wstring_view>(args.value));
    const auto lastStart=capture.rfind('\n');
    unsigned latest{};
    const auto latestStart=lastStart==capture.npos ? 0 : lastStart+1;
    if (std::from_chars(capture.data()+latestStart,capture.data()+capture.size(),latest).ec!=std::errc{}) return;
    if (latest<lastSequence) {
        lastSequence=0;
        writeLog(std::format("UI panel {} restarted its movie trace.",panelIndex));
    }
    std::string_view lines=capture;
    while (!lines.empty() && remaining) {
        const auto end=lines.find('\n');
        const auto line=lines.substr(0,end);
        unsigned sequence{};
        const auto parsed=std::from_chars(line.data(),line.data()+line.size(),sequence);
        if (parsed.ec==std::errc{} && sequence>lastSequence) {
            writeLog(std::format("UI panel {} | {}",panelIndex,line));
            lastSequence=sequence;
            --remaining;
        }
        lines=end==lines.npos ? std::string_view{} : lines.substr(end+1);
    }
}
#endif

#ifdef UDS_LE1_UNIVERSAL
template<class Params>
UFunction* panelMethod(const UClass& panelClass, const char* name, size_t size) {
    auto* function=static_cast<UFunction*>(fieldNamed(&panelClass,name,"Function"));
    return function && static_cast<WORD>(function->ReturnValueOffset)==MAXWORD
        && function->ParmsSize>=size && function->ParmsSize<=sizeof(Params) ? function : nullptr;
}

void syncExtraStats(const FFrame& frame) {
    if (!previewMovieReady.load(std::memory_order_relaxed) || !GMalloc || !*GMalloc) return;
    auto* handler=localObject(frame,"Handler");
    if (!handler || !liveAt(handler,handler->ObjectInternalInteger)
        || !ancestor(handler->Class,"BioSFHandler_PCInventory")
        || handler->Class->PropertySize<offsetof(UBioSFHandler,oPanel)+sizeof(void*)) return;
    auto* panel=static_cast<UBioSFHandler*>(handler)->oPanel;
    if (!panel || !liveAt(panel,panel->ObjectInternalInteger)) return;

    const auto flags=displayFlags.load(std::memory_order_relaxed);
    const bool hide=(flags & (enabledFlag|uds::ShowExtraStats))!=(enabledFlag|uds::ShowExtraStats);
    const bool russian=asi_locale::russian();
    struct PanelState {
        UBioSFPanel* object{};
        int index{-1};
        bool hidden{};
        bool russian{};
        bool confirmed{};
        ULONGLONG nextCheck{};
    };
    static thread_local PanelState state;
    if (state.object!=panel || state.index!=panel->ObjectInternalInteger)
        state={panel,panel->ObjectInternalInteger};
    if (state.hidden!=hide || state.russian!=russian) {
        state.hidden=hide;
        state.russian=russian;
        state.confirmed=false;
        state.nextCheck=0;
    }
    const auto now=GetTickCount64();
    if ((state.confirmed && !hide) || now<state.nextCheck) return;
    state.nextCheck=now+125;

    auto* panelClass=ancestor(panel->Class,"BioSFPanel");
    if (!panelClass || !nameIs(panelClass->Outer,"Engine")) return;
    struct GetBool { FString path; unsigned long value{}; };
    GetBool ready{FString(L"_root.udsExtraStatsReady")};
    if (!invoke(*panel,panelClass,"GetVariableBool",ready,&GetBool::value) || !ready.value) return;
    GetBool current{FString(L"_root.udsHideExtra")};
    GetBool currentLanguage{FString(L"_root.udsUseRussian")};
    if (!invoke(*panel,panelClass,"GetVariableBool",current,&GetBool::value)) return;
    if (!invoke(*panel,panelClass,"GetVariableBool",currentLanguage,&GetBool::value)) return;
    if ((current.value!=0)!=hide || (currentLanguage.value!=0)!=russian) {
        struct SetBool { FString path; unsigned long value; };
        struct InvokeMethod { FString method; };
        auto* setter=panelMethod<SetBool>(*panelClass,"SetVariableBool",offsetof(SetBool,value)+sizeof(unsigned long));
        auto* redraw=panelMethod<InvokeMethod>(*panelClass,"InvokeMethod",sizeof(FString));
        if (!setter || !redraw) return;
        if ((current.value!=0)!=hide) {
            SetBool change{FString(L"_root.udsHideExtra"),hide ? 1ul : 0ul};
            panel->ProcessEvent(setter,&change);
        }
        if ((currentLanguage.value!=0)!=russian) {
            SetBool change{FString(L"_root.udsUseRussian"),russian ? 1ul : 0ul};
            panel->ProcessEvent(setter,&change);
        }
        InvokeMethod refresh{FString(L"udsRefreshExtraStats")};
        panel->ProcessEvent(redraw,&refresh);
    }
    state.confirmed=true;
    state.nextCheck=now+500;
}
#endif

void processInventory(UObject* context, FFrame* frame, void* result) {
#if defined(UDS_LE1_PREVIEW_DIAGNOSTIC) || defined(UDS_LE1_UNIVERSAL)
    enum Route { Weapon, PlaceMovie, ModLines, ModLine, Equipment, FlushInventory, None };
    static constexpr std::array methodNames{"DescribeWeapon","PlaceMovie","ModLines","ModLine","Describe","FlushInventory"};
    static constexpr std::array ownerNames{"EI_Feed","EI_Options","EI_Feed","EI_Feed","EI_Feed","EI_Feed"};
#else
    enum Route { Weapon, PlaceMovie, ModLines, ModLine, Equipment, None };
    static constexpr std::array methodNames{"DescribeWeapon","PlaceMovie","ModLines","ModLine","Describe"};
    static constexpr std::array ownerNames{"EI_Feed","EI_Options","EI_Feed","EI_Feed","EI_Feed"};
#endif
    static std::array<std::atomic<const UStruct*>,None> methods{};
    Route route=None;
    if (frame && frame->Node && frame->Node->Outer) {
        const auto* node=frame->Node;
        for (unsigned i=0; i<methods.size(); ++i) {
            const auto* known=methods[i].load(std::memory_order_relaxed);
           if (known==node || (nameIs(node,methodNames[i]) && nameIs(node->Outer,ownerNames[i])
                                && nameIs(node->Outer->Outer,"SFXGame"))) {
                if (known!=node) methods[i].store(node,std::memory_order_relaxed);
                route=static_cast<Route>(i);
                break;
            }
        }
    }
#ifdef UDS_LE1_UNIVERSAL
    if (!(displayFlags.load(std::memory_order_relaxed)&enabledFlag) && route!=FlushInventory)
        route=None;
#endif
    if (route==ModLines && context && previewMovieReady.load(std::memory_order_relaxed)) {
        PreviewBatch batch;
        ScopedRequest request(previewBatch,batch);
        reinterpret_cast<tProcessInternal*>(original)(context,frame,result);
#ifndef UDS_LE1_UNIVERSAL
        static unsigned remaining=64;
        if (batch.trials && remaining) {
            try {
                writeLog(std::format("Prepared {} of {} {} attachment comparison rows.",batch.previews,batch.trials,batch.category));
                --remaining;
            } catch (...) {}
        }
#endif
        return;
    }
    reinterpret_cast<tProcessInternal*>(original)(context,frame,result);
    try {
        if (route==Weapon && result) updateWeapon(*frame,*static_cast<FString*>(result));
        else if (route==PlaceMovie && context && objects) enablePreviewMovie(*context,*frame);
        else if (route==ModLine && context && result) previewMod(*frame,*context,*static_cast<FString*>(result));
        else if (route==Equipment && context && result) updateEquipment(*frame,*context,*static_cast<FString*>(result));
#if defined(UDS_LE1_PREVIEW_DIAGNOSTIC)
        else if (route==FlushInventory) tracePreviewPanel(*frame);
#elif defined(UDS_LE1_UNIVERSAL)
        else if (route==FlushInventory) syncExtraStats(*frame);
#endif
    } catch (...) {}
}

const BYTE* findCode(ISharedProxyInterface& spi, char* signature, const BYTE* base, size_t imageSize, size_t length) {
    void* address{};
    if (spi.FindPattern(&address,signature) != SPIReturn::Success || !address) return nullptr;
    const auto offset = reinterpret_cast<uintptr_t>(address)-reinterpret_cast<uintptr_t>(base);
    return offset <= imageSize-length ? static_cast<const BYTE*>(address) : nullptr;
}

const BYTE* resolveSlot(ISharedProxyInterface& spi, char* signature, const BYTE* base, size_t imageSize, size_t size) {
    const auto* code = findCode(spi,signature,base,imageSize,7);
    if (!code) return nullptr;
    int32_t displacement{};
    std::memcpy(&displacement,code+3,sizeof(displacement));
    const auto offset = (code-base)+7+displacement;
    return offset >= 0 && static_cast<size_t>(offset) <= imageSize-size ? base+offset : nullptr;
}

bool attachInventory(ISharedProxyInterface* InterfacePtr) {
    if (!InterfacePtr || installed) return false;
#ifndef UDS_LE1_UNIVERSAL
    writeLog(startupMessage,true);
    SPIGameVersion host{};
    if (InterfacePtr->GetHostGame(&host) != SPIReturn::Success || host != SPIGameVersion::LE1)
        return fail("LE1 host was not detected.");
#endif
    const auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != steamTimestamp || nt->OptionalHeader.SizeOfImage != steamImageSize)
        return fail("This test could not match the supported LE1 executable.");

    char allocator[] = "48 8B 0D ?? ?? ?? ?? 48 8B 01 44 8B C3 48 8B D7";
    char names[] = "4C 8D 25 ?? ?? ?? ?? 33 F6 49 8B E9";
    char objectTable[] = "48 8B 05 ?? ?? ?? ?? 4D 8B 0C ?? 4D 85 C9";
    char process[] = "40 53 55 56 57 48 81 EC 88 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 ?? 48 8B 01";
    const auto* allocatorSlot = resolveSlot(*InterfacePtr,allocator,base,steamImageSize,sizeof(void*));
    const auto* namePool = resolveSlot(*InterfacePtr,names,base,steamImageSize,8*sizeof(void*));
    if (!allocatorSlot || !namePool) return fail("Could not resolve the LE1 allocator or name pool.");
    const auto* target = findCode(*InterfacePtr,process,base,steamImageSize,28);
    if (!target) return fail("Could not resolve the LE1 script dispatch.");
    DWORD64 image{};
    const auto address = reinterpret_cast<DWORD64>(target);
    const auto* entry = RtlLookupFunctionEntry(address,&image,nullptr);
    if (!entry || image != reinterpret_cast<DWORD64>(base) || image + entry->BeginAddress != address)
        return fail("The LE1 script dispatch did not match its function boundary.");

    GMalloc = reinterpret_cast<FMallocLike**>(const_cast<BYTE*>(allocatorSlot));
    SFXName::GBioNamePools = reinterpret_cast<const SFXNameEntry**>(const_cast<BYTE*>(namePool));
    objects = reinterpret_cast<const TArray<UObject*>*>(
        resolveSlot(*InterfacePtr,objectTable,base,steamImageSize,sizeof(TArray<UObject*>)));
    if (InterfacePtr->InstallHook(hookName,const_cast<BYTE*>(target),reinterpret_cast<void*>(&processInventory),&original)
        != SPIReturn::Success) return fail("The ASI loader could not install the LE1 inventory hook.");
    installed = true;
#ifdef UDS_LE1_UNIVERSAL
#ifndef UDS_SHARED_SETTINGS
    uds::startInGameSettings(*InterfacePtr);
#endif
    startSettings(*InterfacePtr);
#else
    writeLog(objects ? "Attached. Waiting for Enhanced Inventory."
                     : "Attached. Attachment previews unavailable because the object table did not resolve.");
#endif
    return true;
}

bool detachInventory(ISharedProxyInterface* InterfacePtr) {
    if (!installed) return true;
    if (!InterfacePtr) return false;
#ifdef UDS_LE1_UNIVERSAL
    stopSettingsWorker();
    if (!uds::stopInGameSettings(*InterfacePtr)) return false;
#endif
    if (InterfacePtr->UninstallHook(hookName) != SPIReturn::Success) return false;
    const auto& route=inventoryMovieRoute;
    if (liveAt(route.manager,route.managerIndex)) {
        auto* entry=inventoryTemplate(*route.manager);
        if (entry && entry->PanelResource.Equals(route.resource.c_str(),true))
            entry->PanelResource=FString(inventoryResource);
    }
    previewMovieReady.store(false,std::memory_order_relaxed);
    installed = false;
    return true;
}
}

#ifdef UDS_LE1_UNIVERSAL
namespace uds {
bool saveMenuSettings(const std::filesystem::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey) {
    std::lock_guard lock(settingsMutex);
    const auto result=saveSettingsFile(path,initial,draft,initialHotkey,hotkey);
    if (result.updated) applyDisplaySettings(*result.updated);
    return result.success;
}

bool attachBackend(ISharedProxyInterface* spi, HMODULE dll) {
    if (installed || !dll) return false;
    module=dll;
    return attachInventory(spi);
}

bool detachBackend(ISharedProxyInterface* spi) {
    return detachInventory(spi);
}
}
#else
SPI_PLUGINSIDE_SUPPORT(L"Universal Dynamic Stats LE1 Inventory Test",L"Universal Dynamic Stats project",
    testVersion,SPI_GAME_LE1,SPI_VERSION_ANY)
SPI_PLUGINSIDE_POSTLOAD
SPI_PLUGINSIDE_SEQATTACH
SPI_IMPLEMENT_ATTACH { return attachInventory(InterfacePtr); }
SPI_IMPLEMENT_DETACH { return detachInventory(InterfacePtr); }

BOOL WINAPI DllMain(HMODULE dll,DWORD reason,LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) module = dll;
    return TRUE;
}
#endif
