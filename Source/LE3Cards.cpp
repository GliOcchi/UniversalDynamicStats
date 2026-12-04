#include "UdsRussian.hpp"
#include "LE3Cards.hpp"
#include "LE3AttachmentEffects.hpp"
#include "Diagnostics.hpp"
#include "EngineView.hpp"
#include "MenuCards.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace uds {
namespace {
using std::wstring;
constexpr wchar_t loadoutInfo[]=L"WeaponSelect.weaponInfoMC";
constexpr wchar_t storeInfo[]=L"StoreStage.storeItemBox.Info";
constexpr wchar_t loadoutText[]=L"wpnInfoText";
constexpr wchar_t storeText[]=L"detailText";
constexpr size_t armorRowCapacity=12;
struct SummaryLayout {
    const wchar_t* bars;
    const wchar_t* label=L".Name";
    const wchar_t* fill=L".Bar";
    unsigned first=1;
    float leftInset=24.f;
    float rightInset=3.f;
    float gap=8.f;
    float minValueWidth=28.f;
    float labelScale=1.f;
    int valueSize=15;
    float labelOffsetY=0.f;
};
constexpr SummaryLayout loadoutBars{L"WeaponSelect.Stats.Bar"};
constexpr SummaryLayout benchBars{L"Main.Stats.Bar"};
constexpr float compactLabelOffsetY=1.25f;
constexpr SummaryLayout mwmLoadoutBars{.bars=L"WeaponSelect.Stats.Bar",.leftInset=19.f,.rightInset=2.f,.gap=6.f,
    .labelScale=.76f,.valueSize=12,.labelOffsetY=compactLabelOffsetY};
constexpr SummaryLayout mwmBenchBars{.bars=L"Main.Stats.Bar",.leftInset=19.f,.rightInset=2.f,.gap=6.f,
    .labelScale=.76f,.valueSize=12,.labelOffsetY=compactLabelOffsetY};
constexpr SummaryLayout armorBars{L"mcInfoTall.InfoStats.infoStats.bar",L".powerName",L".bar",0,22.f,0.f,6.f,20.f};
constexpr float privateDepth=8192.f;
constexpr float cardDepth=2.f-16384.f;
constexpr auto missing=std::numeric_limits<float>::quiet_NaN();
constexpr unsigned char storeWeapon=3; // SFXGUIData_Store.EItemType.TYPE_WEAPON
static_assert(sizeof(FASValue)==0x1c && offsetof(FASValue,Type)==0x18);
static_assert(sizeof(FSFXWeaponSelectWeaponData)==0xe4 && sizeof(FStoreItemData)==0x134);
static_assert(sizeof(FSFXWeaponModData)==0x88 && sizeof(FSFXWeaponModUIStat)==0xc);
static_assert(sizeof(USFXGUI_WeaponSelection_execGetCurrentHenchTag_Parms)==0x8);
static_assert(sizeof(USFXWeaponUIDataManager_execGetWeaponModValues_Parms)==0x20);

template<class T> bool valid(const TArray<T>& values,unsigned limit) {
    return values.Count()<=limit && values.Count()<=values.Capacity() && (!values.Count() || values.GetData());
}

wstring copy(const FString& text,unsigned limit) {
    if (!text.Chars() || text.Length()>limit || text.Length()>text.Capacity()) return {};
    return wstring(text.Chars(),text.Length());
}

struct Weak {
    UObject* object{};
    int index{-1};
    void set(UObject* value) { object=value; index=value ? value->ObjectInternalInteger : -1; }
    UObject* get(const View& v) const {
        return index>=0 && unsigned(index)<v.objects.Count() && v.objects.GetData()[index]==object
            && v.live(object) ? object : nullptr;
    }
};

UFunction* method(const View& v,UClass* type,const wchar_t* owner,const wchar_t* name,std::optional<unsigned> size) {
    for (int depth=0;depth<64 && v.live(type);++depth,type=static_cast<UClass*>(type->SuperField)) {
        Name className{};
        if (owner && (!v.name(type,className) || wcscmp(className.data(),owner))) continue;
        auto field=type->Children;
        for (int i=0;i<1024 && v.live(field);++i,field=field->Next) {
            Name fieldName{};
            if (v.name(field,fieldName) && !wcscmp(fieldName.data(),name)
                && v.is(field,L"Core",L"Function",offsetof(UFunction,ParmsSize)+2)) {
                auto function=static_cast<UFunction*>(field);
                return !size || function->ParmsSize==*size ? function : nullptr;
            }
        }
        if (owner) break;
    }
    return nullptr;
}

enum ASKind : unsigned char { ASNumber=2, ASString=3, ASBool=4 };
struct Movie {
    USFXGUIMovie* object{};
    UFunction *getter{}, *setter{}, *getObject{};
    bool bind(const View& v) {
        getter=method(v,object->Class,L"GFxMovie",L"GetVariable",0x2c);
        setter=method(v,object->Class,L"GFxMovie",L"SetVariable",0x2c);
        getObject=method(v,object->Class,L"GFxMovie",L"GetVariableObject",0x20);
        return getter && setter;
    }
    bool ready() const { return object->pMovie && !object->m_bInCache && !object->m_bPendingClose; }
    FASValue get(const wstring& path) const {
        struct { FString path; FASValue result; } p{FString(path.c_str()),{}};
        if (ready()) object->ProcessEvent(getter,&p);
        return std::move(p.result);
    }
    float number(const wstring& path) const {
        const auto val=get(path);
        return val.Type==ASNumber && std::isfinite(val.N) ? val.N : missing;
    }
    wstring text(const wstring& path) const {
        const auto val=get(path);
        return val.Type==ASString ? copy(val.S,65536) : wstring{};
    }
    bool visible(const wstring& path) const {
        const auto val=get(path);
        return val.Type==ASBool && val.B;
    }
    void set(const wstring& path,FASValue value) const {
        struct { FString path; FASValue value; } p{FString(path.c_str()),std::move(value)};
        if (ready()) object->ProcessEvent(setter,&p);
    }
    void setNumber(const wstring& path,float value) const {
        FASValue p{};
        p.Type=ASNumber; p.N=value;
        set(path,std::move(p));
    }
    void setBool(const wstring& path,bool value) const {
        FASValue p{};
        p.Type=ASBool; p.B=value;
        set(path,std::move(p));
    }
    void setText(const wstring& path,const wstring& value) const {
        FASValue p{};
        p.Type=ASString; p.S=FString(value.c_str());
        set(path,std::move(p));
    }
    UGFxValue* clip(const View& view,const wstring& path) const {
        struct { FString path; UClass* type; UGFxValue* result; } p{FString(path.c_str()),nullptr,nullptr};
        if (ready() && getObject) object->ProcessEvent(getObject,&p);
        return view.is(p.result,L"GFxUI",L"GFxValue",sizeof(UGFxValue)) ? p.result : nullptr;
    }
};

struct ClipArg {
    const wchar_t* text{};
    float number{};
    ClipArg(const wchar_t* value):text(value) {}
    ClipArg(float value):number(value) {}
};

struct MovieClip {
    UGFxValue* clip{};
    UFunction* invoke{};
    FASValue call(const wchar_t* name,std::initializer_list<ClipArg> args={}) const {
        struct { FString method; TArray<FASValue> args; FASValue result; } p{FString(name),{},{}};
        p.args.Reserve(static_cast<unsigned>(args.size()));
        for (const auto& arg:args) {
            FASValue value{};
            if (arg.text) {
                value.Type=ASString;
                value.S=FString(arg.text);
            } else {
                value.Type=ASNumber;
                value.N=arg.number;
            }
            p.args.Add(std::move(value));
        }
        clip->ProcessEvent(invoke,&p);
        return std::move(p.result);
    }
};

#pragma pack(push,4)
struct CreateClipParams {
    FString name;
    int depth;
    UClass* type;
    UGFxValue* result;
};
#pragma pack(pop)
static_assert(sizeof(CreateClipParams)==0x24 && offsetof(CreateClipParams,result)==0x1c);

MovieClip bindClip(const View& view,UGFxValue* clip) {
    if (!view.is(clip,L"GFxUI",L"GFxValue",sizeof(UGFxValue))) return {};
    return {clip,method(view,clip->Class,L"GFxValue",L"Invoke",0x3c)};
}

MovieClip drawing(const View& view,const Movie& movie,const wstring& parent,const wstring& name) {
    auto clip=movie.clip(view,parent+L"."+name);
    if (!clip) {
        const auto handle=movie.clip(view,parent);
        if (!handle) return {};
        const auto create=method(view,handle->Class,L"GFxValue",L"CreateEmptyMovieClip",0x24);
        if (!create) return {};
        CreateClipParams p{FString(name.c_str()),int(privateDepth),nullptr,nullptr};
        handle->ProcessEvent(create,&p);
        clip=p.result;
    }
    return bindClip(view,clip);
}

struct ClassLookup {
    const wchar_t* ownerName;
    const wchar_t* loaderName;
    Weak load;
    std::unordered_map<wstring,Weak> results;
    UClass* find(const View& v,UClass* meta,const wstring& path,bool preferLoaded=false) {
        if (path.empty()) return nullptr;
        if (const auto it=results.find(path); it!=results.end()) {
            if (auto value=it->second.get(v)) return static_cast<UClass*>(value);
            results.erase(it);
        }
        if (preferLoaded) {
            const auto dot=path.rfind(L'.');
            if (dot!=wstring::npos) {
                const auto package=path.substr(0,dot);
                const auto name=path.substr(dot+1);
                for (unsigned i=0;i<v.objects.Count();++i) {
                    const auto candidate=v.objects.GetData()[i];
                    Name loadedName{}, loadedPackage{};
                    if (!candidate || candidate->Class!=meta || !v.name(candidate,loadedName)
                        || _wcsicmp(loadedName.data(),name.c_str()) || !v.name(candidate->Outer,loadedPackage)
                        || _wcsicmp(loadedPackage.data(),package.c_str())) continue;
                    if (results.size()>=128) results.clear();
                    results[path].set(candidate);
                    return static_cast<UClass*>(candidate);
                }
            }
        }
        if (!load.get(v)) {
            for (unsigned i=0;i<v.objects.Count();++i) {
                auto candidate=v.objects.GetData()[i];
                Name name{}, package{};
                if (!candidate || candidate->Class!=meta || !v.name(candidate,name) || wcscmp(name.data(),ownerName)
                    || !v.name(candidate->Outer,package) || wcscmp(package.data(),L"SFXGame")) continue;
                load.set(method(v,static_cast<UClass*>(candidate),ownerName,loaderName,24));
                break;
            }
        }
        auto function=static_cast<UFunction*>(load.get(v));
        if (!function || !(function->FunctionFlags & 0x2000)) return nullptr;
        auto owner=static_cast<UClass*>(function->Outer);
        if (!v.live(owner) || !v.live(owner->ClassDefaultObject,true)) return nullptr;
        struct { FString path; UClass* result; } p{FString(path.c_str()),nullptr};
        owner->ClassDefaultObject->ProcessEvent(function,&p);
        if (!v.live(p.result) || p.result->Class!=meta) return nullptr;
        if (results.size()>=128) results.clear();
        results[path].set(p.result);
        return p.result;
    }
};
ClassLookup weapons{L"SFXWeapon",L"LoadWeaponClass"};
ClassLookup attachments{L"SFXWeaponMod",L"LoadModClass"};

const ASFXWeapon* liveWeapon(const View& v,const APawn* pawn,const UClass* type) {
    if (!v.is(pawn,L"Engine",L"Pawn",offsetof(APawn,Weapon)+8)) return nullptr;
    const auto match=[&](const AInventory* item){return v.live(item) && item->Class==type && !item->bDeleteMe;};
    if (match(pawn->Weapon)) return static_cast<ASFXWeapon*>(pawn->Weapon);
    const auto manager=pawn->InvManager;
    if (!v.is(manager,L"Engine",L"InventoryManager",offsetof(AInventoryManager,InventoryChain)+8)) return nullptr;
    auto item=manager->InventoryChain;
    for (int i=0;i<128 && v.is(item,L"Engine",L"Inventory",offsetof(AInventory,Inventory)+8);++i,item=item->Inventory)
        if (match(item)) return static_cast<ASFXWeapon*>(item);
    return nullptr;
}

struct Values {
    enum Row { Weight, Capacity, Rate, Damage, Accuracy, Count };
    std::array<wstring,Count> summary;
    wstring base, current, hip, aim, recoil, aimRecoil, reload, penetration;
    const wchar_t* damageLabel=L"BASE DAMAGE";
    const wchar_t* alternateLabel{};
    wstring alternateDamage;
};
std::span<const wstring> summaryValues(const std::optional<Values>& values) {
    if (!values) return {};
    return values->summary;
}

bool namedClass(const View& v,const UObject* type,const wchar_t* package,const wchar_t* name) {
    Name actual{}, owner{};
    return v.name(type,actual) && !wcscmp(actual.data(),name)
        && v.name(type->Outer,owner) && !wcscmp(owner.data(),package);
}

const UProperty* reflectedProperty(const View& v,const UClass& type,const wchar_t* key,
    const wchar_t* kind,int elementSize,int count,size_t metadataSize=sizeof(UProperty)) {
    auto* property=type.PropertyLink;
    for (int i=0; i<2048 && v.live(property); ++i,property=property->PropertyLinkNext) {
        Name name{};
        if (!v.name(property,name) || wcscmp(name.data(),key)) continue;
        if (!v.is(property,L"Core",kind,metadataSize) || property->ArrayDim!=count
            || property->ElementSize!=elementSize || property->Offset<0
            || property->Offset>type.PropertySize-elementSize*count) return nullptr;
        return property;
    }
    return nullptr;
}

template<class T> T propertyValue(const UObject& object,const UProperty& property) {
    T value;
    std::memcpy(&value,reinterpret_cast<const unsigned char*>(&object)+property.Offset,sizeof(value));
    return value;
}

std::optional<float> weaponFloat(const View& v,const ASFXWeapon& weapon,const wchar_t* key) {
    const auto property=reflectedProperty(v,*weapon.Class,key,L"FloatProperty",sizeof(float),1);
    if (property) {
        const auto value=propertyValue<float>(weapon,*property);
        if (std::isfinite(value) && value>=0.f) return value;
    }
    return {};
}

struct ShotPattern {
    unsigned count{1};
    float damageScale{1.f};
    std::optional<float> chargedScale, tapScale;
    bool plasma{};
};

ShotPattern shotPattern(const View& v,const ASFXWeapon& weapon) {
    enum FireType : unsigned char { InstantHit=0, Projectile=1, Custom=2 };
    const auto& types=weapon.WeaponFireTypes;
    const auto mode=weapon.DefaultFireMode;
    if (!valid(types,16) || mode>=types.Count()) return {};
    const auto fire=types.GetData()[mode];
    const auto declaredBy=[&](const wchar_t* methodName,const wchar_t* package,const wchar_t* type) {
        const auto function=method(v,weapon.Class,nullptr,methodName,{});
        return function && namedClass(v,function->Outer,package,type);
    };
    const bool shotgun=v.is(&weapon,L"SFXGame",L"SFXWeapon_Shotgun_Base",
        offsetof(ASFXWeapon_Shotgun_Base,PelletSpread)+sizeof(TArray<FVector2D>),true);
    ShotPattern result;
    if (shotgun && fire==Custom && declaredBy(L"CustomFire",L"SFXGame",L"SFXWeapon_Shotgun_Base")) {
        const auto& spread=static_cast<const ASFXWeapon_Shotgun_Base&>(weapon).PelletSpread;
        if (valid(spread,128) && spread.Count()>1) result.count=spread.Count();
        return result;
    }
    constexpr auto content=L"SFXGameContent";
    const bool graal=shotgun && fire==Projectile && declaredBy(L"FireAmmunition",content,L"SFXWeapon_Shotgun_Graal");
    const bool talon=fire==InstantHit && v.is(&weapon,L"SFXGame",L"SFXWeapon_Pistol_Base",0,true)
        && declaredBy(L"FireAmmunition",content,L"SFXWeapon_Pistol_Talon");
    if (graal || talon) {
        const auto count=weaponFloat(v,weapon,L"MaxProjectileCount");
        if (count && *count>=2.f && *count<129.f) result.count=static_cast<unsigned>(*count);
        if (graal && result.count>1 && declaredBy(L"GetFireModeBaseDamage",content,L"SFXWeapon_Shotgun_Graal"))
            result.chargedScale=weaponFloat(v,weapon,L"GraalDamageMultiplier");
        return result;
    }
    if (shotgun && fire==Projectile && declaredBy(L"Internal_ProjectileFire",content,L"SFXWeapon_Shotgun_Geth")) {
        const auto& projectiles=weapon.WeaponProjectiles;
        if (!valid(projectiles,16) || mode>=projectiles.Count()
            || !namedClass(v,projectiles.GetData()[mode],content,L"SFXProjectile_GethShotgun")) return result;
        const auto first=weaponFloat(v,weapon,L"FirstHitDamage");
        const auto second=weaponFloat(v,weapon,L"SecondHitDamage");
        const auto third=weaponFloat(v,weapon,L"ThirdHitDamage");
        const float total=first.value_or(0.f)+second.value_or(0.f)+third.value_or(0.f);
        if (first && second && third && std::isfinite(total) && total>0.f) {
            result.damageScale=total;
            result.tapScale=weaponFloat(v,weapon,L"InstantFireDamage");
            // The script launches three projectiles with different damage scales.
            // The result is a same-target shot total, so it has no multiplier suffix.
            result.plasma=true;
        }
    }
    return result;
}

Values read(const ASFXWeapon& weapon,const ASFXWeapon* live,int rank,float maxRank,const ShotPattern& pattern,unsigned display,
    const FSFXWeaponUIStats* mods,const LE3AttachmentEffects* effects) {
    if (std::isfinite(weapon.MaxLevel) && weapon.MaxLevel>1.f) maxRank=weapon.MaxLevel;
    const float progress=std::clamp((float(rank)-1.f)/std::max(1.f,maxRank-1.f),0.f,1.f);
    const auto configured=[&](const FScaledFloat& v) { return std::lerp(v.X,v.Y,progress); };
    const auto value=[&](FScaledFloat ASFXWeapon::*field) {
        if (live) return (live->*field).Value;
        return configured(weapon.*field);
    };
    const auto format=[](float value,bool round=false) {
        auto text=cards::number(value,round);
        return text.empty() ? L"—" : text;
    };
    const auto attachmentValue=[&](FScaledFloat ASFXWeapon::*field,float adjustment) {
        const auto& defaults=weapon.*field;
        const float ranked=configured(defaults);
        const float raw=live ? (live->*field).Value : ranked*defaults.StaticBonus;
        return effects ? effects->scaledValue(ranked,defaults.StaticBonus,raw,adjustment) : raw;
    };
    const auto degrees=[&](float number) {
        auto text=cards::number(number);
        return text.empty() ? L"—" : text+L"°";
    };
    const auto spread=[](float low,float high) {
        auto text=cards::range(low,high);
        return text.empty() ? L"—" : text+L"°";
    };
    Values result;
    const bool roundDamage=(display & RoundDamage)!=0;
    const auto modified=[&](FScaledFloat ASFXWeapon::*field,float ratio) {
        if (ratio==0.f) return value(field);
        // The installed mod may already be reflected in the live property.
        const float base=configured(weapon.*field);
        return std::isfinite(base) ? std::max(0.f,base*(1.f+ratio)) : base;
    };
    const float current=modified(&ASFXWeapon::Damage,mods ? mods->Damage : 0.f);
    const auto damage=[&](float value) {
        auto text=format(value,roundDamage);
        if (pattern.count>1 && text!=L"—") text+=L" ×"+std::to_wstring(pattern.count);
        return text;
    };
    result.base=damage(weapon.Damage.X*pattern.damageScale);
    result.current=damage(current*pattern.damageScale);
    if (pattern.plasma) result.damageLabel=L"CHARGED (3 HITS)";
    if (pattern.tapScale) {
        result.alternateLabel=L"Tap";
        result.alternateDamage=damage(current * pattern.damageScale * *pattern.tapScale);
    } else if (pattern.chargedScale) {
        result.alternateLabel=L"Charged";
        result.alternateDamage=damage(current * *pattern.chargedScale);
    }
    const auto& weight=weapon.EncumbranceWeight;
    result.summary[Values::Weight]=format(effects && effects->hasWeightEffect && effects->complete()
        ? effects->weightValue(configured(weight),weight.StaticBonus)
        : modified(&ASFXWeapon::EncumbranceWeight,mods ? -mods->Weight : 0.f));
    const float magazine=modified(&ASFXWeapon::MagSize,mods ? mods->Magazine : 0.f);
    // GetMagazineSize and GetMaxSpareAmmo truncate their scaled counts.
    result.summary[Values::Capacity]=format(std::trunc(magazine),true);
    const float reserve=attachmentValue(&ASFXWeapon::MaxSpareAmmo,effects ? effects->reserve : 0.f);
    if (!weapon.bInfiniteAmmo && std::isfinite(reserve) && reserve>=0 && reserve<1000000)
        result.summary[Values::Capacity]+=L" / "+cards::number(std::trunc(reserve),true);
    const float rate=modified(&ASFXWeapon::RateOfFire,mods ? mods->FireRate : 0.f);
    result.summary[Values::Rate]=format(std::isfinite(rate) && rate<=0.f ? 60.f : rate,(display & RoundRpm)!=0);
    if (result.summary[Values::Rate]!=L"—")
        result.summary[Values::Rate]+=std::wstring(L" ")+uds_loc::text(L"RPM");
    result.summary[Values::Damage]=result.current;
    // Use the class's accuracy score, before the game's percent normalization.
    const float accuracy=configured(weapon.StatBarAccuracy);
    result.summary[Values::Accuracy]=cards::number(std::isfinite(accuracy) && mods
        ? std::max(0.f,accuracy*(1.f+mods->Accuracy)) : accuracy);
    const float zoomSpread=effects ? effects->zoomSpread : 0.f;
    const float recoil=effects ? effects->recoil : 0.f;
    result.hip=spread(value(&ASFXWeapon::MinAimError),value(&ASFXWeapon::MaxAimError));
    result.aim=spread(attachmentValue(&ASFXWeapon::MinZoomAimError,zoomSpread),
        attachmentValue(&ASFXWeapon::MaxZoomAimError,zoomSpread));
    if (result.summary[Values::Accuracy].empty() || accuracy<=0) result.summary[Values::Accuracy]=result.aim;
    result.recoil=degrees(attachmentValue(&ASFXWeapon::Recoil,recoil));
    result.aimRecoil=degrees(attachmentValue(&ASFXWeapon::ZoomRecoil,recoil));
    result.reload=format(value(&ASFXWeapon::ReloadDuration));
    if (result.reload!=L"—") result.reload+=wstring(L" ")+uds_loc::text(L"s");
    std::optional<float> liveDepth;
    if (live && live->PenetrationBonus.Value>0.f)
        liveDepth=live->DistancePenetrated/100.f+live->PenetrationBonus.Value-1.f;
    const auto depth=penetrationDepth(weapon.DistancePenetrated,configured(weapon.PenetrationBonus),
        weapon.PenetrationBonus.StaticBonus,effects ? effects->penetration : PenetrationAttachments{},liveDepth);
    if (depth) {
        wchar_t text[32]{};
        swprintf_s(text,L"%ls%.2f%ls",depth.approximate ? L"~" : L"",depth.meters,uds_loc::text(L"m"));
        result.penetration=text;
    }
    return result;
}

std::optional<Values> readWeapon(const View& view,UClass* meta,const wstring& key,const APawn* pawn,
    int rank,float maxRank,unsigned display,const FSFXWeaponUIStats* mods,const LE3AttachmentEffects* effects) {
    const auto type=weapons.find(view,meta,key);
    const auto cdo=type ? type->ClassDefaultObject : nullptr;
    if (!view.is(cdo,L"SFXGame",L"SFXWeapon",offsetof(ASFXWeapon,StatBarAccuracy)+sizeof(FScaledFloat),true)) return {};
    const auto equipped=pawn ? liveWeapon(view,pawn,type) : nullptr;
    const auto& defaults=*static_cast<const ASFXWeapon*>(cdo);
    return read(defaults,equipped,rank,maxRank,shotPattern(view,equipped ? *equipped : defaults),display,mods,effects);
}

struct CardText {
    wstring metrics, handlingHeader, spread, recoil, footer;
};

wstring nativeFont(const wstring& html);

CardText cardText(const Values& v,float width,const wstring& face) {
    const auto row=[&](const wstring& first,const wstring& second,const wstring& third,int size,const wchar_t* color) {
        return L"<textformat leftmargin='15' tabstops='["+std::to_wstring(int(width*.35f))+L","+
            std::to_wstring(int(width*.68f))+L"]'><font face='"+face+L"' color='"+color+L"' size='"+
            std::to_wstring(size)+L"'>"+first+L"\t"+second+L"\t"+third+L"</font></textformat><br>";
    };
    const wstring space=L"<font size='7'>&nbsp;</font><br>";
    const wstring rowSpace=L"<font size='5'>&nbsp;</font><br>";
    const auto emphasis=[](const wstring& text,const wchar_t* color) {
        return wstring(L"<font color='")+color+L"'><b>"+text+L"</b></font>";
    };
    const auto metric=[&](const wstring& text,const wchar_t* color,const wchar_t* separator) {
        const auto split=text.find(separator);
        if (split==wstring::npos) return emphasis(text,color);
        return emphasis(text.substr(0,split),color)+L"<font size='14' color='#A0D6F5'>"
            +text.substr(split)+L"</font>";
    };
    const int metricSize=width<370.f ? 23 : 27;
    const auto& rate=v.summary[Values::Rate];
    const auto unitAt=asi_locale::russian() ? rate.find(L' ') : wstring::npos;
    const auto rateUnit=unitAt==wstring::npos ? wstring{} : rate.substr(unitAt+1);
    const auto rateMetric=metric(rate.substr(0,unitAt),L"#F2FAFF",L" ");
    const auto current=v.current==v.base ? wstring{} :
        asi_locale::with(uds_loc::text(L"Current {damage}"), L"{damage}", emphasis(v.current,L"#F2FAFF"));
    return {
        space+row(uds_loc::text(v.damageLabel),uds_loc::text(L"FIRE RATE"),uds_loc::text(L"MAG / RESERVES"),12,L"#A0D6F5")
            +row(metric(v.base,L"#68DDFF",L" ×"),rateMetric,
                metric(v.summary[Values::Capacity],L"#F2FAFF",L" /"),metricSize,L"#EDF8FF")
            +(!current.empty() || !rateUnit.empty() ? row(current,rateUnit,L"",13,L"#92D4F6") : wstring{})
            +(v.alternateLabel ? row(wstring(uds_loc::text(v.alternateLabel))+L"  "+emphasis(v.alternateDamage,L"#F2FAFF"),
                L"",L"",12,L"#92D4F6") : wstring{})+space,
        space+row(uds_loc::text(L"HANDLING"),uds_loc::text(L"HIP"),uds_loc::text(L"AIM"),12,L"#96D7F5")+rowSpace,
        rowSpace+row(uds_loc::text(L"SPREAD"),emphasis(v.hip,L"#F2FAFF"),emphasis(v.aim,L"#F2FAFF"),14,L"#A0D6F5")+rowSpace,
        rowSpace+row(uds_loc::text(L"RECOIL"),emphasis(v.recoil,L"#F2FAFF"),emphasis(v.aimRecoil,L"#F2FAFF"),14,L"#A0D6F5")+space,
        space+row(std::wstring(uds_loc::text(L"RELOAD"))+L"  "+emphasis(v.reload,L"#F2FAFF"),
            std::wstring(uds_loc::text(L"WEIGHT"))+L"  "+emphasis(v.summary[Values::Weight],L"#F2FAFF"),
            v.penetration.empty() ? wstring{} : std::wstring(uds_loc::text(L"PEN"))+L"  "+emphasis(v.penetration,L"#F2FAFF"),14,L"#A0D6F5")+space
    };
}

constexpr wchar_t bodyFont[]=L"AeroLight Shared";

wstring nativeFont(const wstring& html) {
    const auto begin=html.find(L"face=");
    if (begin==wstring::npos || begin+6>=html.size()) return bodyFont;
    const auto quote=html[begin+5];
    if (quote!=L'"' && quote!=L'\'') return bodyFont;
    const auto end=html.find(quote,begin+6);
    if (end==wstring::npos || end==begin+6 || end-begin>80) return bodyFont;
    const auto face=html.substr(begin+6,end-begin-6);
    return face.find_first_of(L"<>&\"'")==wstring::npos ? face : bodyFont;
}

wstring plainHtml(const wstring& text) {
    wstring escaped;
    for (wchar_t ch:text) {
        if (ch==L'&') escaped+=L"&amp;";
        else if (ch==L'<') escaped+=L"&lt;";
        else if (ch==L'>') escaped+=L"&gt;";
        else escaped+=ch;
    }
    return escaped;
}

struct SummaryLabel {
    wstring face, value;
    float originalX{missing}, appliedX{missing}, available{missing};
    float originalY{}, originalScaleX{100.f}, originalScaleY{100.f};
    int fontSize{};
    bool applied{};
    bool highlighted{};
};

wstring summaryMarkup(const SummaryLabel& label,int size) {
    const auto split=label.value.find(L' ');
    const auto number=plainHtml(label.value.substr(0,split));
    const auto suffix=split==wstring::npos ? wstring{} : plainHtml(label.value.substr(split));
    auto html=L"<p align='right'><font face='"+label.face+L"' size='"+std::to_wstring(size)
        +L"' color='"+(label.highlighted ? L"#89F2D7" : L"#F2FAFF")+L"'><b>"+number+L"</b>";
    if (!suffix.empty()) {
        html+=L"<font size='"+std::to_wstring(std::max(8,size-4))+L"' color='#A3D8F5'>"
            +suffix+L"</font>";
    }
    return html+L"</font></p>";
}

unsigned writeSummary(const View& view,const Movie& movie,const SummaryLayout& layout,
    std::span<SummaryLabel> labels,std::span<const wstring> values={},std::span<const wstring> equipped={}) {
    constexpr int maxSize=15;
    struct RowLayout {
        wstring path;
        float valueX{}, labelX{}, labelY{};
        bool fits{};
    };
    std::array<RowLayout,armorRowCapacity> rows;
    if (labels.size()>rows.size()) return 0;
    for (size_t i=0;i<labels.size();++i) {
        auto& row=rows[i];
        row.path=layout.bars+std::to_wstring(i+layout.first);
        const auto name=row.path+layout.label;
        const auto field=row.path+L".udsValue";
        auto& label=labels[i];
        const float nameX=movie.number(name+L"._x");
        const bool moved=std::abs(nameX-label.appliedX)<.1f;
        const float x=moved ? label.originalX : nameX;
        const bool exists=std::isfinite(movie.number(field+L"._width"));
        const auto reset=[&] {
            if (exists) movie.setBool(field+L"._visible",false);
            if (moved) {
                movie.setNumber(name+L"._x",x);
                if (layout.labelScale!=1.f) {
                    movie.setNumber(name+L"._y",label.originalY);
                    movie.setNumber(name+L"._xscale",label.originalScaleX);
                    movie.setNumber(name+L"._yscale",label.originalScaleY);
                }
            }
            label={};
        };
        if (i>=values.size() || values[i].empty()) {
            if (!label.value.empty()) reset();
            continue;
        }
        row.labelY=moved ? label.originalY : movie.number(name+L"._y");
        const float width=movie.number(name+L"._width")/(moved ? layout.labelScale : 1.f);
        const float nameWidth=movie.number(name+L".textWidth")*layout.labelScale;
        row.labelX=x-width*layout.labelScale+nameWidth+layout.leftInset;
        row.valueX=x+layout.leftInset+nameWidth+layout.gap;
        const float available=x+width-layout.rightInset-row.valueX;
        if (!std::isfinite(row.labelY) || !std::isfinite(available) || nameWidth<=0.f || available<layout.minValueWidth) {
            reset();
            continue;
        }
        const auto& value=values[i];
        const bool highlighted=i<equipped.size() && value!=equipped[i];
        const bool changed=!exists || !moved || std::abs(label.available-available)>=.1f
            || label.value!=value || label.highlighted!=highlighted;
        if (!exists) {
            const auto target=bindClip(view,movie.clip(view,row.path));
            if (!target.invoke) continue;
            target.call(L"createTextField",{L"udsValue",privateDepth,row.valueX,row.labelY,available,28.f});
            if (!std::isfinite(movie.number(field+L"._width"))) continue;
            movie.setBool(field+L".selectable",false);
            movie.setBool(field+L".html",true);
            movie.setBool(field+L".embedFonts",true);
            movie.setBool(field+L".wordWrap",false);
            movie.setBool(field+L"._visible",false);
        }
        if (changed) {
            label.face=nativeFont(movie.text(name+L".htmlText"));
            label.value=value;
            label.highlighted=highlighted;
            label.originalX=x;
            label.originalY=row.labelY;
            if (!moved && layout.labelScale!=1.f) {
                label.originalScaleX=movie.number(name+L"._xscale");
                label.originalScaleY=movie.number(name+L"._yscale");
                if (!std::isfinite(label.originalScaleX) || !std::isfinite(label.originalScaleY)) {
                    reset();
                    continue;
                }
            }
            label.available=available;
            label.applied=false;
            movie.setNumber(field+L"._width",available);
            // Preserve glyph proportions and prefer the standard size whenever the value fits.
            for (label.fontSize=layout.valueSize; label.fontSize>=10; --label.fontSize) {
                movie.setText(field+L".htmlText",summaryMarkup(label,label.fontSize));
                const float rendered=movie.number(field+L".textWidth");
                if (std::isfinite(rendered) && rendered>0.f && rendered+4.f<=available) break;
            }
            if (label.fontSize<10) {
                reset();
                continue;
            }
        }
        row.fits=true;
    }

    unsigned count=0;
    std::array<std::optional<float>,maxSize+1> topOffsets;
    for (size_t i=0;i<labels.size();++i) {
        const auto& row=rows[i];
        if (!row.fits) continue;
        auto& label=labels[i];
        ++count;
        if (label.applied) continue;
        const auto field=row.path+L".udsValue";
        auto& topOffset=topOffsets[label.fontSize];
        if (!topOffset) {
            auto sample=label;
            sample.value=L"00";
            movie.setText(field+L".htmlText",summaryMarkup(sample,label.fontSize));
            const float height=movie.number(field+L".textHeight");
            topOffset=-(std::isfinite(height) && height>0.f ? height : float(label.fontSize))*.5f-1.f;
        }
        const float barCenter=movie.number(row.path+layout.fill+L"._y");
        const float center=std::isfinite(barCenter) ? barCenter : row.labelY+12.f;
        movie.setText(field+L".htmlText",summaryMarkup(label,label.fontSize));
        const auto name=row.path+layout.label;
        if (layout.labelScale!=1.f) {
            movie.setNumber(name+L"._xscale",label.originalScaleX*layout.labelScale);
            movie.setNumber(name+L"._yscale",label.originalScaleY*layout.labelScale);
            movie.setNumber(name+L"._y",center+(row.labelY-center)*layout.labelScale+layout.labelOffsetY);
        }
        movie.setNumber(name+L"._x",row.labelX);
        movie.setNumber(field+L"._x",row.valueX);
        movie.setNumber(field+L"._y",center+*topOffset);
        movie.setBool(field+L"._visible",true);
        label.appliedX=row.labelX;
        label.applied=true;
    }
    return count;
}

void roundedPath(const MovieClip& draw,float left,float top,float right,float bottom,
    float upper,float lower,float small) {
    draw.call(L"moveTo",{left+upper,top});
    draw.call(L"lineTo",{right-small,top});
    draw.call(L"curveTo",{right,top,right,top+small});
    draw.call(L"lineTo",{right,bottom-lower});
    draw.call(L"curveTo",{right,bottom,right-lower,bottom});
    draw.call(L"lineTo",{left+small,bottom});
    draw.call(L"curveTo",{left,bottom,left,bottom-small});
    draw.call(L"lineTo",{left,top+upper});
    draw.call(L"curveTo",{left,top,left+upper,top});
}

void roundedBox(const MovieClip& draw,const MovieClip& shade,float left,float top,float right,float bottom,
    unsigned light,unsigned dark) {
    const float height=bottom-top;
    const float upper=std::min(14.f,height*.45f);
    const float lower=std::min(18.f,height*.48f);
    constexpr float small=4.f;
    draw.call(L"lineStyle");
    draw.call(L"beginFill",{float(dark),100.f});
    roundedPath(draw,left,top,right,bottom,upper,lower,small);
    draw.call(L"endFill");
    draw.call(L"lineStyle",{2.5f,float(0x52C3FF),14.f});
    roundedPath(draw,left,top,right,bottom,upper,lower,small);
    draw.call(L"lineStyle",{.85f,float(0x77CEFF),68.f});
    roundedPath(draw,left,top,right,bottom,upper,lower,small);
    if (!shade.invoke) return;

    // Keep the shading on its own display layer so its segments cannot cut gaps in the opaque base.
    const auto curveInset=[](float radius,float edge) {
        const float t=1.f-std::sqrt(std::clamp(edge/radius,0.f,1.f));
        return radius*t*t;
    };
    const auto leftAt=[&](float y) { return left+1.f+std::max(curveInset(upper,y-top),curveInset(small,bottom-y)); };
    const auto rightAt=[&](float y) { return right-1.f-std::max(curveInset(small,y-top),curveInset(lower,bottom-y)); };
    constexpr int bands=12;
    for (int i=0;i<bands;++i) {
        const float y0=top+1.f+(height-2.f)*float(i)/float(bands);
        const float y1=top+1.f+(height-2.f)*float(i+1)/float(bands);
        const float alpha=(1.f-(float(i)+.5f)/float(bands))*88.f;
        shade.call(L"beginFill",{float(light),alpha});
        shade.call(L"moveTo",{leftAt(y0),y0});
        shade.call(L"lineTo",{rightAt(y0),y0});
        shade.call(L"lineTo",{rightAt(y1),y1});
        shade.call(L"lineTo",{leftAt(y1),y1});
        shade.call(L"lineTo",{leftAt(y0),y0});
        shade.call(L"endFill");
    }
}

struct Session {
    Weak identity;
    void* player{};
    Movie movie;
    wstring lore, applied, markup, key;
    std::optional<Values> stats;
    std::array<SummaryLabel,Values::Count> labels;
    int row{-2};
    ULONGLONG refresh{};
    unsigned summary{}, display{};
    bool decorated{}, showingInfo{}, compactSummary{};
    float y{missing};
};
Session loadout, store;
using BenchMods=std::array<int,4>;
struct BenchSession {
    Session panel;
    BenchMods selected, installed;
};
BenchSession bench;

struct ArmorSession {
    Weak identity;
    void* player{};
    Movie movie;
    std::array<SummaryLabel,armorRowCapacity> labels;
    ULONGLONG refresh{};
    unsigned summary{};
    LE3MenuStatus status{};
};
ArmorSession armor;

LE3MenuStatus updateArmor(const View& view,USFXGUIMovie* focus,bool enabled,ULONGLONG now) {
    using Status=LE3MenuStatus;
    if (armor.identity.get(view)!=focus || armor.player!=focus->pMovie) {
        armor={};
        armor.identity.set(focus);
        armor.player=focus->pMovie;
        armor.movie.object=focus;
    }
    auto& movie=armor.movie;
    if ((!movie.getter || !movie.setter) && !movie.bind(view)) return Status::BindFailed;
    if (!enabled) {
        if (armor.summary) armor.summary=writeSummary(view,movie,armorBars,armor.labels);
        armor.refresh=0;
        return Status::Idle;
    }
    if (now<armor.refresh) return armor.status;
    armor.refresh=now+80;
    if (movie.visible(L"mcInfoTall.InfoStats.ShowingInfo") || !movie.visible(L"mcInfoTall.InfoStats.infoStats._visible"))
        return armor.status=Status::Idle;
    std::array<wstring,armorRowCapacity> values;
    unsigned visibleRows=0;
    for (size_t i=0;i<values.size();++i) {
        const auto row=armorBars.bars+std::to_wstring(i);
        if (!movie.visible(row+L"._visible")) break;
        ++visibleRows;
        // The stock callback doubles the bonus fraction for the bar's range.
        // OldPowerValue retains that input, even when the bar fills completely.
        auto percent=cards::number(movie.number(row+L".OldPowerValue")*50.f);
        if (percent.empty()) continue;
        values[i]=percent==L"0" ? L"0%" : L"+"+percent+L"%";
    }
    armor.summary=writeSummary(view,movie,armorBars,armor.labels,values);
    return armor.status=visibleRows && armor.summary==visibleRows ? Status::Armor : Status::ArmorIncomplete;
}

bool compactWeaponSummary();

bool bindSession(const View& view,Session& session,USFXGUIMovie* movie,bool weaponSummary) {
    if (session.identity.get(view)!=movie || session.player!=movie->pMovie) {
        session={};
        session.identity.set(movie);
        session.player=movie->pMovie;
        session.movie.object=movie;
        session.compactSummary=weaponSummary && compactWeaponSummary();
        return session.movie.bind(view);
    }
    return session.movie.getter && session.movie.setter;
}

void clearCard(Session& s,const wstring& info,const wstring& field,const wstring& clip) {
    if (!s.applied.empty() && s.movie.text(field+L".htmlText")==s.applied)
        s.movie.setText(info+L".text",s.lore);
    if (s.decorated) s.movie.setBool(clip+L"._visible",false);
    s.lore.clear(); s.applied.clear(); s.markup.clear(); s.decorated=false; s.y=missing;
}

void description(const View& view,Session& s,const wstring& info,const wstring& field,const wstring& clip,const Values* values) {
    auto& m=s.movie;
    if (!values) { clearCard(s,info,field,clip); return; }
    const float width=m.number(field+L"._width"), x=m.number(field+L"._x");
    if (!std::isfinite(width) || !std::isfinite(x) || width<280 || width>800) return;
    const auto existing=m.text(field+L".htmlText");
    if (existing!=s.applied) s.lore=existing;
    if (s.lore.empty()) return;
    const auto groups=cardText(*values,width,nativeFont(s.lore));
    const auto header=groups.metrics+groups.handlingHeader;
    const auto spread=header+groups.spread;
    const auto handling=spread+groups.recoil;
    const auto markup=handling+groups.footer;
    if (!s.applied.empty() && existing==s.applied && markup==s.markup) return;
    m.setText(info+L".text",groups.metrics);
    const float metricsBottom=m.number(field+L".textHeight");
    m.setText(info+L".text",header);
    const float headerBottom=m.number(field+L".textHeight");
    m.setText(info+L".text",spread);
    const float spreadBottom=m.number(field+L".textHeight");
    m.setText(info+L".text",handling);
    const float handlingBottom=m.number(field+L".textHeight");
    m.setText(info+L".text",markup);
    const float height=m.number(field+L".textHeight");
    m.setText(info+L".text",markup+L"<br>"+s.lore);
    s.applied=m.text(field+L".htmlText");
    if (s.decorated) m.setBool(clip+L"._visible",false);
    s.decorated=false;
    if (s.applied==s.lore) { s.applied.clear(); return; }
    s.markup=markup;
    if (s.applied.empty() || !std::isfinite(height) || !std::isfinite(metricsBottom) || !std::isfinite(handlingBottom)
        || metricsBottom<30 || handlingBottom-metricsBottom<20 || height-handlingBottom<16) return;
    const auto draw=drawing(view,m,info,L"udsCard");
    if (!draw.invoke) return;
    auto depth=draw.call(L"getDepth");
    if (depth.Type==ASNumber && depth.N==privateDepth) {
        draw.call(L"swapDepths",{cardDepth});
        depth=draw.call(L"getDepth");
    }
    if (depth.Type!=ASNumber || depth.N!=cardDepth) return;
    draw.call(L"clear");
    const auto shade=drawing(view,m,clip,L"udsShading");
    if (shade.invoke) shade.call(L"clear");
    const float right=width-4.f;
    const float second=width*.35f+4.f, third=width*.68f+4.f;
    roundedBox(draw,shade,3.f,3.f,second-4.f,metricsBottom,0x225487,0x102D55);
    roundedBox(draw,shade,second,3.f,third-4.f,metricsBottom,0x1D4B7B,0x0E2A51);
    roundedBox(draw,shade,third,3.f,right,metricsBottom,0x1D4B7B,0x0E2A51);
    roundedBox(draw,shade,3.f,metricsBottom+4.f,right,handlingBottom,0x1D4B7B,0x0E2A51);
    roundedBox(draw,shade,3.f,handlingBottom+4.f,right,height+2.f,0x1D4B7B,0x0E2A51);
    draw.call(L"lineStyle",{.55f,float(0x65B2E5),32.f});
    for (float edge:{headerBottom,spreadBottom}) {
        if (std::isfinite(edge) && edge>metricsBottom+6.f && edge<handlingBottom-6.f) {
            draw.call(L"moveTo",{14.f,edge});
            draw.call(L"lineTo",{right-14.f,edge});
        }
    }
    const auto painted=m.number(clip+L"._width");
    if (!std::isfinite(painted) || painted<right-4.f) return;
    m.setNumber(clip+L"._x",x);
    m.setBool(clip+L"._visible",true);
    s.decorated=true;
    s.y=missing;
}

USFXGUIMovie* focused(const View& v,const UGameEngine* engine,APlayerController*& pc,USFXGUIInteraction*& ui) {
    if (!v.is(engine,L"Engine",L"GameEngine",offsetof(UEngine,GamePlayers)+16)
        || !valid(engine->GamePlayers,8) || !engine->GamePlayers.Count()) return nullptr;
    auto local=engine->GamePlayers.GetData()[0];
    if (!v.is(local,L"Engine",L"LocalPlayer",offsetof(ULocalPlayer,ViewportClient)+8)) return nullptr;
    pc=local->Actor;
    if (!v.is(pc,L"Engine",L"PlayerController",offsetof(AController,Pawn)+8)) return nullptr;
    auto viewport=local->ViewportClient;
    if (!v.is(viewport,L"GFxUI",L"GFxGameViewportClient",offsetof(UGFxGameViewportClient,GFxUIController)+8)) return nullptr;
    auto controller=static_cast<UGFxGameViewportClient*>(viewport)->GFxUIController;
    if (!v.is(controller,L"SFXGame",L"SFXGUIInteraction",sizeof(UObject))) return nullptr;
    ui=static_cast<USFXGUIInteraction*>(controller);
    static Weak callback;
    if (!callback.get(v)) callback.set(method(v,controller->Class,L"SFXGUIInteraction",L"GetFocusMovieForPlayerController",16));
    if (auto func=static_cast<UFunction*>(callback.get(v))) {
        USFXGUIInteraction_execGetFocusMovieForPlayerController_Parms p{};
        p.oPlayerController=pc;
        controller->ProcessEvent(func,&p);
        return p.ReturnValue;
    }
    return nullptr;
}

struct BenchState {
    const UObject* owner;
    const USFXGUIMovie* loadout;
    USFXGUIMovie* stats;
    const USFXGUIMovie* controls;
    const USFXWeaponUIDataManager* data;
    int row;
    BenchMods chosen, installed;
    bool validSelection;
};

const std::filesystem::path& dlcDirectory() {
    static const auto directory=[] {
        wchar_t executable[4096]{};
        const auto length=GetModuleFileNameW(nullptr,executable,static_cast<DWORD>(std::size(executable)));
        if (!length || length>=std::size(executable)) return std::filesystem::path{};
        return std::filesystem::path(executable).parent_path().parent_path().parent_path()/L"BioGame/DLC";
    }();
    return directory;
}

bool mwmInstalled() {
    static const bool installed=[] {
        const auto& directory=dlcDirectory();
        std::error_code error;
        return !directory.empty() && std::filesystem::is_regular_file(
            directory/L"DLC_MOD_MWM/CookedPCConsole/Startup_DLC_MOD_MWM.pcc",error);
    }();
    return installed;
}

bool compactWeaponSummary() {
    std::error_code error;
    return mwmInstalled() && std::filesystem::is_regular_file(
        dlcDirectory()/L"DLC_MOD_MyriadProBegoneLE3/CookedPCConsole/SFXGUI_Fonts.pcc",error);
}

bool isMwmBenchOwner(const View& view,const UObject* owner) {
    if (!view.is(owner,L"SFXGame",L"SFXGUIMovieExtension",sizeof(UObject))) return false;
    const UField* type=owner->Class;
    for (unsigned i=0;i<64 && view.live(type);++i,type=type->SuperField) {
        Name name{};
        if (view.name(type,name) && (!_wcsicmp(name.data(),L"SFXGUIExt_MWM_WeaponMods")
            || !_wcsicmp(name.data(),L"SFXGUIExt_MWM_WeaponModsRE"))) return true;
    }
    return false;
}

UClass* mwmBenchClass(const View& view,const USFXGUIMovie& loadoutMovie) {
    static Weak cachedClass, checkedLoadout;
    if (auto type=static_cast<UClass*>(cachedClass.get(view))) return type;
    if (checkedLoadout.get(view)==&loadoutMovie) return nullptr;
    checkedLoadout.set(const_cast<USFXGUIMovie*>(&loadoutMovie));
    const auto meta=loadoutMovie.Class->Class;
    for (unsigned i=0;i<view.objects.Count();++i) {
        const auto candidate=view.objects.GetData()[i];
        Name name{};
        if (candidate && candidate->Class==meta && view.name(candidate,name)
            && !_wcsicmp(name.data(),L"SFXGUIExt_MWM_WeaponModsRE")) {
            cachedClass.set(candidate);
            return static_cast<UClass*>(candidate);
        }
    }
    return nullptr;
}

UObject* mwmBenchExtension(const View& view,USFXGUIMovie& loadoutMovie) {
    const auto type=mwmBenchClass(view,loadoutMovie);
    if (!type) return nullptr;
    static Weak callback;
    if (!callback.get(view)) callback.set(method(view,loadoutMovie.Class,L"SFXGUIMovie",L"GetExtension",0x10));
    const auto func=static_cast<UFunction*>(callback.get(view));
    if (!func) return nullptr;
    USFXGUIMovie_execGetExtension_Parms p{};
    p.classObj=type;
    loadoutMovie.ProcessEvent(func,&p);
    return isMwmBenchOwner(view,p.ReturnValue) ? p.ReturnValue : nullptr;
}

bool isMwmBenchMovie(const View& view,const USFXGUIMovie* movie) {
    Name resource{};
    return view.is(movie,L"SFXGame",L"SFXGUIMovie",offsetof(USFXGUIMovie,MovieAlpha)+sizeof(float)+sizeof(DWORD))
        && movie->pMovie && !movie->m_bInCache && !movie->m_bPendingClose
        && view.name(movie->MovieInfo,resource)
        && (!_wcsicmp(resource.data(),L"WeaponModStatsRE") || !_wcsicmp(resource.data(),L"WeaponModStats"))
        && isMwmBenchOwner(view,movie->Outer);
}

bool visibleMwmBench(const View& view,USFXGUIMovie* movie) {
    if (!isMwmBenchMovie(view,movie)) return false;
    const auto& panelSession=bench.panel;
    if (panelSession.identity.get(view)==movie && panelSession.player==movie->pMovie && panelSession.movie.getter)
        return panelSession.movie.visible(L"Main._visible");
    Movie panel{movie};
    return panel.bind(view) && panel.visible(L"Main._visible");
}

struct ActiveMovies {
    TArray<USFXGUIMovie*> open, textures;
};
static_assert(sizeof(ActiveMovies)==0x20);

bool getActiveMovies(const View& view,USFXGUIInteraction& ui,ActiveMovies& movies) {
    static Weak callback;
    if (!callback.get(view)) callback.set(method(view,ui.Class,L"SFXGUIInteraction",L"GetAllMovies",0x20));
    const auto func=static_cast<UFunction*>(callback.get(view));
    if (!func) return false;
    // GetAllMovies produces two owning arrays in the caller's parameter buffer.
    ui.ProcessEvent(func,&movies);
    return true;
}

USFXGUIMovie* mwmBenchMovie(const View& view,USFXGUIInteraction& ui) {
    ActiveMovies p{};
    if (!getActiveMovies(view,ui,p)) return nullptr;
    for (const auto* movies:{&p.textures,&p.open}) {
        if (!valid(*movies,128)) continue;
        for (unsigned i=0;i<movies->Count();++i) {
            const auto movie=movies->GetData()[i];
            if (visibleMwmBench(view,movie)) return movie;
        }
    }
    return nullptr;
}

std::optional<BenchState> readBench(const View& view,const UObject* owner,USFXGUIMovie* textureMovie=nullptr) {
    constexpr auto minStock=offsetof(USFXGUIExt_WeaponMods,NumRemainingFramesToMipFadingRestore)+sizeof(int)+sizeof(DWORD);
    if (view.is(owner,L"SFXGame",L"SFXGUIExt_WeaponMods",minStock)) {
        const auto& ext=*static_cast<const USFXGUIExt_WeaponMods*>(owner);
        return BenchState{owner,ext.WeaponSelect,ext.ModStatsDisplay,ext.ModModsDisplay,ext.DataManager,
            ext.CurrentModifyWeaponID,{ext.CurrentChosenMods[0],ext.CurrentChosenMods[1],-1,-1},
            {ext.CurrentMods[0],ext.CurrentMods[1],-1,-1},ext.CurrentModSelectionIsValid!=0};
    }
    if (!isMwmBenchOwner(view,owner)) return {};

    // MWM uses a separate extension with four slots. Resolve its fields from the loaded class.
    struct Fields {
        Weak type;
        const UProperty *loadout, *stats, *controls, *data, *row, *chosen, *installed;
        UFunction* validSelection;
    };
    static Fields fields{};
    const auto type=owner->Class;
    if (fields.type.get(view)!=type) {
        const auto find=[&](const wchar_t* name,const wchar_t* kind,int size,int count=1) {
            return reflectedProperty(view,*type,name,kind,size,count);
        };
        fields={
            {},find(L"WeaponSelect",L"ObjectProperty",sizeof(void*)),
            find(L"ModStatsDisplay",L"ObjectProperty",sizeof(void*)),
            find(L"ModModsDisplay",L"ObjectProperty",sizeof(void*)),
            find(L"DataManager",L"ObjectProperty",sizeof(void*)),
            find(L"CurrentModifyWeaponID",L"IntProperty",sizeof(int)),
            find(L"CurrentChosenMods",L"IntProperty",sizeof(int),BenchMods{}.size()),
            find(L"CurrentMods",L"IntProperty",sizeof(int),BenchMods{}.size()),
            method(view,type,nullptr,L"IsCurrentModSelectionValid",4)
        };
        fields.type.set(type);
    }
    if ((!textureMovie && !fields.stats) || !fields.row || !fields.chosen || !fields.installed || !fields.validSelection)
        return {};
    const auto loadoutMovie=fields.loadout ? propertyValue<USFXGUIMovie*>(*owner,*fields.loadout)
        : static_cast<USFXGUIMovie*>(owner->Outer);
    auto data=fields.data ? propertyValue<USFXWeaponUIDataManager*>(*owner,*fields.data) : nullptr;
    if (!data && view.is(loadoutMovie,L"SFXGame",L"SFXGUI_WeaponSelection",offsetof(USFXGUI_WeaponSelection,DataManager)+8))
        data=static_cast<USFXGUI_WeaponSelection*>(loadoutMovie)->DataManager;
    const auto stats=textureMovie ? textureMovie : propertyValue<USFXGUIMovie*>(*owner,*fields.stats);
    const auto controls=fields.controls ? propertyValue<USFXGUIMovie*>(*owner,*fields.controls) : nullptr;
    DWORD validChoice{};
    const_cast<UObject*>(owner)->ProcessEvent(fields.validSelection,&validChoice);
    return BenchState{owner,loadoutMovie,stats,controls,data,propertyValue<int>(*owner,*fields.row),
        propertyValue<BenchMods>(*owner,*fields.chosen),propertyValue<BenchMods>(*owner,*fields.installed),
        validChoice!=0};
}

std::optional<BenchState> modExtension(const View& view,const USFXGUIMovie* focus,bool inLoadout) {
    if (!view.is(focus,L"SFXGame",L"SFXGUIMovie",offsetof(USFXGUIMovie,m_aMovieExtensions)+16)) return {};
    if (inLoadout) {
        const auto& extensions=focus->m_aMovieExtensions;
        if (!valid(extensions,32)) return {};
        for (unsigned i=0;i<extensions.Count();++i) {
            const auto state=readBench(view,extensions.GetData()[i]);
            if (state && state->loadout==focus && state->stats) return state;
        }
        return {};
    }
    const auto state=readBench(view,focus->Outer);
    return state && (focus==state->stats || focus==state->controls) ? state : std::nullopt;
}

FSFXWeaponUIStats modPreview(const USFXWeaponUIDataManager& data,const BenchMods& selected) {
    constexpr float FSFXWeaponUIStats::* fields[]={&FSFXWeaponUIStats::Accuracy,&FSFXWeaponUIStats::Damage,
        &FSFXWeaponUIStats::FireRate,&FSFXWeaponUIStats::Magazine,&FSFXWeaponUIStats::Weight};
    FSFXWeaponUIStats preview{};
    // Match GetModStatsForLevel: take the highest unlocked row for each stat in each slot.
    if (!valid(data.ModUIData,4096)) return preview;
    for (const int index:selected) {
        if (index<0 || unsigned(index)>=data.ModUIData.Count()) continue;
        const auto& mod=data.ModUIData.GetData()[index];
        if (!valid(mod.Stats,128)) continue;
        const int rank=std::max(1,mod.Level);
        std::array<int,std::size(fields)> best{};
        FSFXWeaponUIStats slot{};
        for (unsigned i=0;i<mod.Stats.Count();++i) {
            const auto& effect=mod.Stats.GetData()[i];
            if (effect.Type>=std::size(fields) || effect.Level>rank || effect.Level<=best[effect.Type]
                || !std::isfinite(effect.Value)) continue;
            best[effect.Type]=effect.Level;
            slot.*fields[effect.Type]=effect.Value;
        }
        for (const auto field:fields) preview.*field+=slot.*field;
    }
    return preview;
}

#pragma pack(push,4)
struct CurrentAttachments {
    int row;
    SFXName hench;
    TArray<SFXName> result;
};
#pragma pack(pop)
static_assert(sizeof(CurrentAttachments)==0x1c && offsetof(CurrentAttachments,result)==0xc);

std::optional<std::span<const SFXName>> savedAttachments(const View& view,const UGameEngine* engine,
    const wstring& weaponPath,SFXName hench) {
    if (!view.is(engine,L"SFXGame",L"SFXEngine",offsetof(USFXEngine,PlayerWeaponMods)+16)) return {};
    const auto& sfx=*static_cast<const USFXEngine*>(engine);
    // The stock loadout reads the player's and squadmates' records from the engine.
    const auto find=[&](const TArray<FWeaponModSaveRecord>& records) -> std::optional<std::span<const SFXName>> {
        if (!valid(records,4096)) return {};
        for (unsigned i=0;i<records.Count();++i) {
            const auto& record=records.GetData()[i];
            Name name{};
            if (!view.name(record.WeaponClassName,name) || _wcsicmp(name.data(),weaponPath.c_str())) continue;
            const auto& mods=record.WeaponModClassNames;
            if (!valid(mods,32)) return {};
            return std::span<const SFXName>(mods.GetData(),mods.Count());
        }
        return std::span<const SFXName>{};
    };
    Name tag{};
    if (!view.name(hench,tag)) return {};
    if (!_wcsicmp(tag.data(),L"None")) return find(sfx.PlayerWeaponMods);
    if (!valid(sfx.HenchmanRecords,64)) return {};
    for (unsigned i=0;i<sfx.HenchmanRecords.Count();++i) {
        const auto& record=sfx.HenchmanRecords.GetData()[i];
        if (record.Tag==hench) return find(record.WeaponMods);
    }
    return {};
}

void readAttachmentEffects(const View& view,const USFXWeaponUIDataManager& data,
    const FSFXWeaponModData& mod,LE3AttachmentEffects& result) {
    const auto path=copy(mod.ClassPath,511);
    const auto type=attachments.find(view,data.Class->Class,path,true);
    const auto cdo=type ? type->ClassDefaultObject : nullptr;
    if (!view.is(cdo,L"SFXGame",L"SFXWeaponMod",offsetof(USFXWeaponMod,GameEffects)+16,true)) {
        result.markIncomplete();
        return;
    }
    const auto& effects=static_cast<const USFXWeaponMod*>(cdo)->GameEffects;
    if (!valid(effects,256)) {
        result.markIncomplete();
        return;
    }
    const int level=std::max(1,mod.Level);
    for (unsigned i=0;i<effects.Count();++i) {
        const auto& effect=effects.GetData()[i];
        if (effect.Level!=level) continue;
        Name name{};
        if (view.name(effect.EffectClassName,name)) result.add(name.data(),effect.EffectValue);
        else result.markIncomplete();
    }
}

LE3AttachmentEffects previewAttachmentEffects(const View& view,const USFXWeaponUIDataManager& data,
    const BenchMods& selected) {
    LE3AttachmentEffects result;
    if (!valid(data.ModUIData,4096)) {
        result.markIncomplete();
        return result;
    }
    for (const int index:selected) {
        if (index<0 || unsigned(index)>=data.ModUIData.Count()) continue;
        readAttachmentEffects(view,data,data.ModUIData.GetData()[index],result);
    }
    return result;
}

LE3AttachmentEffects installedAttachmentEffects(const View& view,const UGameEngine* engine,
    USFXWeaponUIDataManager& data,int weaponRow,const wstring& weaponPath,SFXName hench) {
    LE3AttachmentEffects result;
    auto installed=savedAttachments(view,engine,weaponPath,hench);
    CurrentAttachments p{weaponRow,hench,{}};
    if (!installed) {
        const auto getAttachments=method(view,data.Class,L"SFXWeaponUIDataManager",L"GetCurrentWeaponMods",0x1c);
        if (getAttachments) {
            data.ProcessEvent(getAttachments,&p);
            if (valid(p.result,32)) installed=std::span<const SFXName>(p.result.GetData(),p.result.Count());
        }
    }
    if (!installed) {
        result.markIncomplete();
        return result;
    }
    if (installed->empty()) return {};
    if (!valid(data.ModUIData,4096) || !data.ModUIData.Count()) {
        result.markIncomplete();
        return result;
    }
    const auto begin=data.ModUIData.GetData(), end=begin+data.ModUIData.Count();
    for (const auto& mod:*installed) {
        Name path{};
        if (!view.name(mod,path)) {
            result.markIncomplete();
            continue;
        }
        if (!_wcsicmp(path.data(),L"None")) continue;
        const size_t length=wcslen(path.data());
        const auto match=std::find_if(begin,end,[&](const FSFXWeaponModData& entry) {
            return entry.ClassPath.Chars() && entry.ClassPath.Length()==length
                && entry.ClassPath.Capacity()>=length && !_wcsnicmp(entry.ClassPath.Chars(),path.data(),length);
        });
        if (match!=end) readAttachmentEffects(view,data,*match,result);
        else result.markIncomplete();
    }
    return result;
}

std::optional<FSFXWeaponUIStats> installedMods(const View& view,USFXGUI_WeaponSelection& panel,
    const UGameEngine* engine,USFXWeaponUIDataManager& data,int weaponRow,const wstring& weaponPath,
    LE3AttachmentEffects& effects) {
    USFXGUI_WeaponSelection_execGetCurrentHenchTag_Parms hench{};
    // Player loadouts are always stored on the engine, even before the pawn has a live weapon.
    if (panel.CurrentPawnID!=-1) {
        const auto getHench=method(view,panel.Class,L"SFXGUI_WeaponSelection",L"GetCurrentHenchTag",0x8);
        if (!getHench) return {};
        panel.ProcessEvent(getHench,&hench);
    }
    Name tag{};
    if (!view.name(hench.ReturnValue,tag) || (panel.CurrentPawnID!=-1 && !wcscmp(tag.data(),L"None"))) return {};
    effects=installedAttachmentEffects(view,engine,data,weaponRow,weaponPath,hench.ReturnValue);
    const auto getMods=method(view,data.Class,L"SFXWeaponUIDataManager",L"GetWeaponModValues",0x20);
    if (!getMods) return {};

    USFXWeaponUIDataManager_execGetWeaponModValues_Parms selected{};
    selected.nWeapIndex=weaponRow;
    selected.nmHench=hench.ReturnValue;
    data.ProcessEvent(getMods,&selected);
    const auto& mods=selected.ReturnValue;
    if (!std::isfinite(mods.Accuracy) || !std::isfinite(mods.Damage) || !std::isfinite(mods.FireRate)
        || !std::isfinite(mods.Magazine) || !std::isfinite(mods.Weight)) return {};
    return mods;
}

std::optional<LE3MenuStatus> updateBench(const View& view,const BenchState& extension,
    const USFXGUIMovie* focus,bool enabled,unsigned display,ULONGLONG now) {
    using Status=LE3MenuStatus;
    auto movie=extension.stats;
    constexpr auto minMovie=offsetof(USFXGUIMovie,MovieAlpha)+sizeof(float)+sizeof(DWORD);
    if (!view.is(movie,L"SFXGame",L"SFXGUIMovie",minMovie) || movie->Outer!=extension.owner
        || !movie->pMovie || movie->m_bInCache || movie->m_bPendingClose) return {};
    if (focus==extension.loadout && !movie->m_bDesiresFocus && !isMwmBenchMovie(view,movie)) return {};
    auto& s=bench.panel;
    if (!bindSession(view,s,movie,isMwmBenchOwner(view,extension.owner))) return Status::BindFailed;
    if (!s.movie.visible(L"Main._visible")) return {};
    const auto& layout=s.compactSummary ? mwmBenchBars : benchBars;
    if (!enabled) {
        if (s.summary) s.summary=writeSummary(view,s.movie,layout,s.labels);
        s.row=-2; s.stats.reset();
        return Status::Idle;
    }
    const auto data=extension.data;
    if (!view.is(data,L"SFXGame",L"SFXWeaponUIDataManager",offsetof(USFXWeaponUIDataManager,MaxWeaponLevel)+4)
        || !valid(data->WeaponUIData,4096)) return Status::WaitingForData;
    const int row=extension.row;
    const auto& installed=extension.installed;
    // The bench retains its last valid comparison while a conflicting combination is highlighted.
    const auto selected=extension.validSelection ? extension.chosen : s.row==row && s.stats ? bench.selected : installed;
    if (s.row!=row || s.display!=display || bench.selected!=selected || bench.installed!=installed || now>=s.refresh) {
        s.row=row; s.display=display; s.refresh=now+240; bench.selected=selected; bench.installed=installed;
        s.stats.reset();
        std::optional<Values> equipped;
        if (row>=0 && unsigned(row)<data->WeaponUIData.Count()) {
            const auto& entry=data->WeaponUIData.GetData()[row];
            const auto path=copy(entry.ClassPath,511);
            const auto preview=modPreview(*data,selected);
            const auto previewEffects=previewAttachmentEffects(view,*data,selected);
            s.stats=readWeapon(view,movie->Class->Class,path,nullptr,entry.Level,data->MaxWeaponLevel,display,&preview,&previewEffects);
            if (installed!=selected) {
                const auto baseline=modPreview(*data,installed);
                const auto baselineEffects=previewAttachmentEffects(view,*data,installed);
                equipped=readWeapon(view,movie->Class->Class,path,nullptr,entry.Level,data->MaxWeaponLevel,display,&baseline,&baselineEffects);
            }
        }
        s.summary=writeSummary(view,s.movie,layout,s.labels,summaryValues(s.stats),summaryValues(equipped));
    }
    if (!s.stats) return Status::UnresolvedWeapon;
    return s.summary==Values::Count ? Status::WeaponMods : Status::WeaponModsIncomplete;
}

LE3MenuStatus update(Runtime runtime,const UGameEngine* engine,bool enabled,unsigned display) {
    using Status=LE3MenuStatus;
    if (!enabled && !armor.summary && !loadout.summary && !bench.panel.summary && loadout.applied.empty() && store.applied.empty())
        return Status::Idle;
    if (!GMalloc || !*GMalloc || !runtime.objects || !runtime.pools) return Status::AllocatorMissing;
    static ULONGLONG idleUntil{};
    const auto now=GetTickCount64();
    if (now<idleUntil) return Status::Idle;
    View v{*static_cast<const TArray<UObject*>*>(runtime.objects),static_cast<const SFXNameEntry* const*>(runtime.pools)};
    if (!valid(v.objects,8000000)) return Status::WaitingForData;
    APlayerController* pc{};
    USFXGUIInteraction* ui{};
    auto focus=focused(v,engine,pc,ui);
    if (v.is(focus,L"SFXGame",L"SFXSFHandler_Personalization",offsetof(USFXGUIMovie,pMovie)+sizeof(void*))
        && focus->pMovie && !focus->m_bPendingClose && !focus->m_bInCache)
        return updateArmor(v,focus,enabled,now);
    const bool inLoadout=v.is(focus,L"SFXGame",L"SFXGUI_WeaponSelection",offsetof(USFXGUI_WeaponSelection,EntryWeaponGroup)+1);
    if (const auto extension=modExtension(v,focus,inLoadout)) {
        if (const auto result=updateBench(v,*extension,focus,enabled,display,now)) return *result;
    }
    auto recentLoadout=inLoadout ? focus : static_cast<USFXGUIMovie*>(loadout.identity.get(v));
    const bool mwmLoadout=v.is(recentLoadout,L"SFXGame",L"SFXGUI_WeaponSelection",sizeof(USFXGUIMovie))
        && mwmInstalled();
    static ULONGLONG loadoutSeen{};
    if (inLoadout) loadoutSeen=now;
    if (ui && mwmLoadout) {
        // MWM can attach to the stock selector when another mod supplies its movie.
        const UObject* owner{};
        if (recentLoadout->pMovie && !recentLoadout->m_bPendingClose && !recentLoadout->m_bInCache
            && (inLoadout || now-loadoutSeen<2500)) {
            owner=mwmBenchExtension(v,*recentLoadout);
            if (const auto extension=readBench(v,owner)) {
                if (const auto result=updateBench(v,*extension,focus,enabled,display,now)) return *result;
            }
        }
        static Weak cachedMovie, movieLoadout;
        static ULONGLONG nextSearch{};
        if (movieLoadout.get(v)!=recentLoadout) {
            movieLoadout.set(recentLoadout);
            cachedMovie.set(nullptr);
            nextSearch=0;
        }
        auto movie=static_cast<USFXGUIMovie*>(cachedMovie.get(v));
        if (!visibleMwmBench(v,movie) && now>=nextSearch && now-loadoutSeen<2500) {
            nextSearch=now+120;
            movie=mwmBenchMovie(v,*ui);
            cachedMovie.set(movie);
        }
        if (isMwmBenchMovie(v,movie)) {
            auto& s=bench.panel;
            if (bindSession(v,s,movie,true) && s.movie.visible(L"Main._visible")) {
                if (const auto extension=readBench(v,movie->Outer,movie)) {
                    if (const auto result=updateBench(v,*extension,focus,enabled,display,now)) return *result;
                }
                return Status::MWMBenchFieldsMissing;
            }
        } else if (!inLoadout && (now-loadoutSeen<2500 || owner || (v.live(focus) && isMwmBenchOwner(v,focus->Outer)))) {
            return Status::MWMBenchMovieMissing;
        }
    }
    const bool inStore=!inLoadout && v.is(focus,L"SFXGame",L"SFXGUI_Store",offsetof(USFXGUI_Store,WeaponDataManager)+8);
    if ((!inLoadout && !inStore) || !focus->pMovie || focus->m_bPendingClose || focus->m_bInCache) {
        idleUntil=now+120;
        return Status::Idle;
    }
    auto& s=inLoadout ? loadout : store;
    if (!bindSession(v,s,focus,inLoadout)) return Status::BindFailed;
    auto& m=s.movie;
    const auto& layout=s.compactSummary ? mwmLoadoutBars : loadoutBars;
    const wstring info=inLoadout ? loadoutInfo : storeInfo;
    const auto field=info+L"."+(inLoadout ? loadoutText : storeText);
    const auto clip=info+L".udsCard";
    if (!enabled) {
        clearCard(s,info,field,clip);
        if (s.summary) s.summary=writeSummary(v,m,layout,s.labels);
        s.row=-2; s.stats.reset();
        return Status::Idle;
    }
    int row=-1,rank=1;
    float maxRank=10;
    wstring key;
    const APawn* pawn=nullptr;
    USFXWeaponUIDataManager* loadoutData=nullptr;
    if (inLoadout) {
        auto panel=static_cast<USFXGUI_WeaponSelection*>(focus);
        auto data=panel->DataManager;
        if (!panel->LoadoutLoaded || !v.is(data,L"SFXGame",L"SFXWeaponUIDataManager",offsetof(USFXWeaponUIDataManager,MaxWeaponLevel)+4)
            || !valid(data->WeaponUIData,4096)) return Status::WaitingForData;
        loadoutData=data;
        row=panel->InWeaponSelection ? panel->CurrentlySelectedSelectionWeapon : panel->CurrentlySelectedLoadoutWeapon;
        maxRank=data->MaxWeaponLevel;
        if (row>=0 && unsigned(row)<data->WeaponUIData.Count()) {
            const auto& entry=data->WeaponUIData.GetData()[row];
            key=copy(entry.ClassPath,511);
            rank=entry.Level;
        }
        if (panel->CurrentPawnID==-1) pawn=pc->Pawn;
    } else {
        auto panel=static_cast<USFXGUI_Store*>(focus);
        if (!panel->bUIIsInitialized) return Status::WaitingForData;
        const auto selected=m.number(L"StoreStage.storeInventory.StoreVListHolder.selectedIndex");
        if (valid(panel->StoreItems,4096) && std::isfinite(selected) && selected>=0 && selected<panel->StoreItems.Count()) {
            row=int(selected);
            const auto& entry=panel->StoreItems.GetData()[row];
            if (entry.ItemType==storeWeapon) key=copy(entry.ItemClassName,511);
        }
    }
    const bool showingInfo=inLoadout && m.visible(L"WeaponSelect.ShowingInfo");
    const bool refreshView=(showingInfo!=s.showingInfo);
    s.showingInfo=showingInfo;
    const bool changed=s.row!=row || s.key!=key;
    if (changed || refreshView || s.display!=display || now>=s.refresh) {
        s.row=row; s.key=key; s.display=display; s.refresh=now+240;
        if (inStore && !key.empty()) {
            const auto data=static_cast<USFXGUI_Store*>(focus)->WeaponDataManager;
            if (v.is(data,L"SFXGame",L"SFXWeaponUIDataManager",offsetof(USFXWeaponUIDataManager,MaxWeaponLevel)+4)
                && valid(data->WeaponUIData,4096)) {
                maxRank=data->MaxWeaponLevel;
                for (unsigned i=0;i<data->WeaponUIData.Count();++i) {
                    const auto& entry=data->WeaponUIData.GetData()[i];
                    const auto& path=entry.ClassPath;
                    if (path.Chars() && path.Length()==key.size() && path.Capacity()>=path.Length()
                        && !_wcsnicmp(path.Chars(),key.c_str(),key.size())) {
                        rank=std::clamp(entry.Level,0,99)+1; // Store displays the level granted by the purchase.
                        break;
                    }
                }
            }
        }
        std::optional<FSFXWeaponUIStats> modifiers;
        LE3AttachmentEffects effects;
        if (loadoutData && !key.empty()) {
            effects.markIncomplete();
            modifiers=installedMods(v,*static_cast<USFXGUI_WeaponSelection*>(focus),engine,*loadoutData,row,key,effects);
        }
        auto stats=readWeapon(v,focus->Class->Class,key,pawn,rank,maxRank,display,
            modifiers ? &*modifiers : nullptr,loadoutData ? &effects : nullptr);
        if (inLoadout && !showingInfo && (stats || s.summary))
            s.summary=writeSummary(v,m,layout,s.labels,summaryValues(stats));
        if (!inLoadout || showingInfo) description(v,s,info,field,clip,stats ? &*stats : nullptr);
        s.stats=std::move(stats);
    }
    if (s.decorated) {
        const float y=m.number(field+L"._y");
        if (std::isfinite(y) && s.y!=y) { m.setNumber(clip+L"._y",y); s.y=y; }
    }
    if (!s.stats) return key.empty() ? Status::NoWeapon : Status::UnresolvedWeapon;
    if (inStore) return s.decorated ? Status::Store : Status::StoreTextOnly;
    if (showingInfo) return s.decorated ? Status::Details : Status::DetailsTextOnly;
    if (s.summary!=Values::Count) return Status::SummaryIncomplete;
    return mwmLoadout ? Status::MWMLoadout : Status::Loadout;
}

LE3MenuStatus safeUpdate(Runtime runtime,const UGameEngine* engine,bool enabled,unsigned display) noexcept {
    try { return update(runtime,engine,enabled,display); }
    catch (const std::exception&) { return LE3MenuStatus::WaitingForData; }
}

#ifdef UDS_LE3_DIAGNOSTICS
void inspectMenus(Runtime runtime,const UGameEngine* engine,LE3MenuProbe& output) {
    if (!GMalloc || !*GMalloc || !runtime.objects || !runtime.pools) return;
    View view{*static_cast<const TArray<UObject*>*>(runtime.objects),static_cast<const SFXNameEntry* const*>(runtime.pools)};
    if (!valid(view.objects,8000000)) return;
    size_t offset{};
    const auto put=[&](std::string_view text) {
        const auto count=std::min(text.size(),output.size()-offset-1);
        std::copy_n(text.begin(),count,output.begin()+offset);
        offset+=count;
        output[offset]=0;
    };
    const auto putName=[&](const UObject* object) {
        Name name{};
        if (!view.name(object,name)) { put("-"); return; }
        for (wchar_t ch:name) {
            if (!ch || offset+1>=output.size()) break;
            const bool allowed=(ch>=L'A' && ch<=L'Z') || (ch>=L'a' && ch<=L'z')
                || (ch>=L'0' && ch<=L'9') || ch==L'_';
            output[offset++]=allowed ? static_cast<char>(ch) : '_';
        }
        output[offset]=0;
    };
    const auto describe=[&](const USFXGUIMovie* movie) {
        if (!view.is(movie,L"SFXGame",L"SFXGUIMovie",offsetof(USFXGUIMovie,MovieAlpha)+8)) { put("-"); return; }
        putName(movie->Class);
        put("/");
        putName(movie->MovieInfo);
        put("/");
        putName(view.live(movie->Outer) ? movie->Outer->Class : nullptr);
        put(movie->m_bInCache || movie->m_bPendingClose ? "(inactive)" : movie->pMovie ? "(ready)" : "(unbound)");
        if (isMwmBenchMovie(view,movie)) {
            Movie panel{const_cast<USFXGUIMovie*>(movie)};
            if (!panel.bind(view)) { put("(bind failed)"); return; }
            const auto visible=panel.get(L"Main._visible");
            put(visible.Type==ASBool ? (visible.B ? "(visible)" : "(hidden)") : "(visibility unknown)");
            if (visible.Type==ASBool && visible.B)
                put(readBench(view,movie->Outer,panel.object) ? "(fields ready)" : "(fields missing)");
        }
    };
    APlayerController* pc{};
    USFXGUIInteraction* ui{};
    const auto focus=focused(view,engine,pc,ui);
    put(mwmInstalled() ? "MWM=yes; focus=" : "MWM=no; focus=");
    describe(focus);
    ActiveMovies movies{};
    if (!ui || !getActiveMovies(view,*ui,movies)) { put("; movie list unavailable"); return; }
    const auto appendMovies=[&](std::string_view label,const TArray<USFXGUIMovie*>& entries) {
        put(label);
        if (!valid(entries,128)) { put("invalid"); return; }
        if (!entries.Count()) { put("empty"); return; }
        for (unsigned i=0;i<std::min(12u,entries.Count());++i) {
            if (i) put(", ");
            describe(entries.GetData()[i]);
        }
    };
    appendMovies("; textures=",movies.textures);
    appendMovies("; open=",movies.open);
}

void safeInspectMenus(Runtime runtime,const UGameEngine* engine,LE3MenuProbe& output) noexcept {
    try { inspectMenus(runtime,engine,output); }
    catch (const std::exception&) {}
}
#endif
}

void bindLE3CardAllocator(const void* slot) noexcept {
    GMalloc=static_cast<FMallocLike**>(const_cast<void*>(slot));
}

LE3MenuStatus updateLE3Cards(Runtime runtime,const void* engine,bool enabled,unsigned display) noexcept {
    __try { return safeUpdate(runtime,static_cast<const UGameEngine*>(engine),enabled,display); }
    __except (GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return LE3MenuStatus::WaitingForData;
    }
}

#ifdef UDS_LE3_DIAGNOSTICS
void captureLE3MenuProbe(Runtime runtime,const void* engine,LE3MenuProbe& output) noexcept {
    __try { safeInspectMenus(runtime,static_cast<const UGameEngine*>(engine),output); }
    __except (GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        output[0]=0;
    }
}
#endif
}
