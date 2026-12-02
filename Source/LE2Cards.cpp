#include "LE2Cards.hpp"
#include "ArmorText.hpp"
#include "EngineView.hpp"
#include "MenuCards.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace uds {
static_assert(offsetof(UBioSFPanel,MovieResource)+offsetof(FBioScaleformResource,Dummy2)==0x68);
bool menuMovieReady(const UBioSFPanel& panel) noexcept {
    // LE2's native GetVariableInt dereferences this movie pointer even during teardown.
    return panel.IsVisible && panel.bInitialized && !panel.bToBeRemoved && panel.MovieResource.Dummy2;
}
namespace {
using std::wstring;
constexpr auto widget = L"ChoiceGuiInstance.rightPaneInfo.InfoType1";
const wstring field = wstring(widget) + L".detailText";
const wstring clip = wstring(widget) + L".udsWeaponCards";
const wstring fieldY = field + L"._y";
const wstring clipY = clip + L"._y";
constexpr float privateDepth=8192.f;
// Choice.InfoType1: Mask at SWF depth 1 covers depths 2–4; detailText is at 3.
constexpr float backgroundDepth=2.f-16384.f;
constexpr auto selected = L"ChoiceGuiInstance.vList.selectedIndex";
using namespace cards;

template<class T> bool valid(const TArray<T>& a, unsigned limit) {
    return a.Count() <= limit && a.Count() <= a.Capacity() && (!a.Count() || a.GetData());
}
template<class T> T first(const TArray<T>& a, T missing = {}) {
    return valid(a,128) && a.Count() ? a.GetData()[0] : missing;
}
struct Weak {
    UObject* value{};
    int index{-1};
    void set(UObject* p) { value=p; index=p ? p->ObjectInternalInteger : -1; }
    bool matches(const View& v, const UObject* p) const {
        return value && value==p && index>=0 && unsigned(index)<v.objects.Count()
            && v.objects.GetData()[index]==p && v.live(p);
    }
};

enum Method { Available, Integer, Real, String, Invoke, InvokeArgs, SetReal, Count };
struct Panel {
    UBioSFPanel* object{};
    std::array<UFunction*,Count> functions{};
    void dispatch(Method method,void* parameters) const {
        if (menuMovieReady(*object)) object->ProcessEvent(functions[method],parameters);
    }
    bool bind(const View& v) {
        const wchar_t* names[] = {L"IsAvailable",L"GetVariableInt",L"GetVariableFloat",L"GetVariableString",
            L"InvokeMethod",L"InvokeMethodArgs",L"SetVariableFloat"};
        constexpr size_t sizes[] = {20,20,20,32,16,32,20};
        auto c = static_cast<UStruct*>(object->Class);
        for (int level=0; c && level<64; ++level,c=static_cast<UStruct*>(c->SuperField)) {
            Name owner{};
            if (!v.name(c,owner) || wcscmp(owner.data(),L"BioSFPanel")) continue;
            auto f=c->Children;
            for (int i=0; f && i<512 && v.live(f); ++i,f=f->Next) {
                Name name{};
                if (!v.name(f,name)) break;
                for (int j=0;j<Count;++j) if (!wcscmp(name.data(),names[j])
                    && v.is(f,L"Core",L"Function",offsetof(UFunction,ParmsSize)+2)) {
                    auto fn=static_cast<UFunction*>(f);
                    if ((fn->FunctionFlags & 0x400) && fn->ParmsSize==sizes[j]) functions[j]=fn;
                }
            }
            break;
        }
        return std::all_of(functions.begin(),functions.end(),[](auto p){return p!=nullptr;});
    }
    template<class T> T get(Method m,const wstring& path) const {
        // UE3 parameter blocks use four-byte packing. FString storage is owned by the game allocator.
        struct Params { FString path; T result; } p{FString(path.c_str()),{}};
        dispatch(m,&p);
        return std::move(p.result);
    }
    bool exists(const wstring& path) const { return get<DWORD>(Available,path)!=0; }
    float real(const wstring& path) const { return get<float>(Real,path); }
    void setReal(const wstring& path,float value) const {
        struct { FString path; float value; } p{FString(path.c_str()),value};
        dispatch(SetReal,&p);
    }
    wstring string(const wstring& path) const {
        auto s=get<FString>(String,path);
        return s.Length()<=65536 && s.Length()<=s.Capacity() ? wstring(s.Chars(),s.Length()) : L"";
    }
    void call(const wstring& path) const {
        FString p(path.c_str());
        dispatch(Invoke,&p);
    }
    struct Arg {
        const wchar_t* text{};
        float number{};
        Arg(const wchar_t* s) : text(s) {}
        Arg(float n) : number(n) {}
    };
    void call(const wstring& path,std::initializer_list<Arg> args) const {
        struct { FString path; TArray<FASParams> args; } p{FString(path.c_str()),{}};
        p.args.Reserve(static_cast<UINT>(args.size()));
        for (const auto& arg : args) {
            FASParams a{};
            // Engine.BioSFSharedBase.ASParamTypes in LE2.
            if (arg.text) { a.Type=2; a.sVar=FString(arg.text); }
            else { a.Type=1; a.fVar=arg.number; }
            p.args.Add(std::move(a));
        }
        dispatch(InvokeArgs,&p);
    }
    void description(const wstring& html) const {
        call(L"ChoiceGuiInstance.SetDescription",{html.c_str()});
    }
};

struct Selection {
    APlayerController* pc{};
    UBioSFPanel* panel{};
    USFXSeqAct_ChooseLoadoutBase* selector{};
    USFXGameChoiceGUIData* data{};
    bool slots{};
    bool appearance{};
};
// Resolve the active selector before reading any weapon or armor rows.
Selection active(const View& v,const UGameEngine* e) {
    if (!v.is(e,L"Engine",L"GameEngine",offsetof(UEngine,GamePlayers)+16)) return {};
    auto player=first(e->GamePlayers);
    if (!v.is(player,L"Engine",L"LocalPlayer",offsetof(ULocalPlayer,ViewportClient)+8)) return {};
    auto pc=player->Actor;
    if (!v.is(pc,L"Engine",L"PlayerController",offsetof(APlayerController,m_oCachedScaleFormManager)+8)) return {};
    auto manager=pc->m_oCachedScaleFormManager;
    if (!manager && v.is(player->ViewportClient,L"Engine",L"GameViewportClient",offsetof(UGameViewportClient,m_pScaleFormManager)+8))
        manager=player->ViewportClient->m_pScaleFormManager;
    if (!v.is(manager,L"Engine",L"BioSFManager",offsetof(UBioSFManager,m_FocusPanel)+8)) return {};
    auto panel=manager->m_FocusPanel;
    if (!v.is(panel,L"Engine",L"BioSFPanel",0x174) || !menuMovieReady(*panel)) return {};
    const auto isAppearance=[&](UBioSFHandler* h) {
        return v.is(h,L"SFXGame",L"SFXSFHandler_Personalization",offsetof(UBioSFHandler,oPanel)+8)
            && h->oPanel==panel;
    };
    if (isAppearance(panel->m_DefaultHandler)) return {pc,panel,nullptr,nullptr,false,true};
    auto handler=static_cast<UBioSFHandler_ChoiceGUI*>(panel->m_DefaultHandler);
    auto isChoice=[&](UBioSFHandler* h){return v.is(h,L"SFXGame",L"BioSFHandler_ChoiceGUI",
        offsetof(UBioSFHandler_ChoiceGUI,m_ChoiceData)+8) && h->oPanel==panel;};
    if (!isChoice(handler)) {
        if (!valid(panel->ScriptHandlers,32)) return {};
        handler=nullptr;
        for (unsigned i=0;i<panel->ScriptHandlers.Count();++i) {
            auto candidate=panel->ScriptHandlers.GetData()[i];
            if (isAppearance(candidate)) return {pc,panel,nullptr,nullptr,false,true};
            if (isChoice(candidate)) {handler=static_cast<UBioSFHandler_ChoiceGUI*>(candidate);break;}
        }
    }
    if (!handler || !v.is(handler->m_ChoiceData,L"SFXGame",L"SFXGameChoiceGUIData",offsetof(USFXGameChoiceGUIData,lstChoices)+16)) return {};
    const auto& callback=handler->__InputCallback__Delegate;
    auto selector=static_cast<USFXSeqAct_ChooseLoadoutBase*>(callback.Object);
    if (!v.is(selector,L"SFXGame",L"SFXSeqAct_ChooseLoadoutBase",offsetof(USFXSeqAct_ChooseLoadoutBase,CurrentPawn)+4)
        || !valid(handler->m_ChoiceData->lstChoices,1024)) return {};
    const auto rows=handler->m_ChoiceData->lstChoices.Count();
    if (selector->SubMenu==handler && valid(selector->SubMenuEnabledWeapons,1024)
        && selector->SubMenuEnabledWeapons.Count()==rows)
        return {pc,panel,selector,handler->m_ChoiceData,false};
    Name callbackName{};
    if (selector->TopMenu==handler && v.name(callback.FunctionName,callbackName)
        && !wcscmp(callbackName.data(),L"TopMenuHandler")
        && handler->m_ChoiceData->m_srSubTitle==selector->ButtonText_CustomizeWeapons
        && valid(selector->WeaponMenuEnabledWeaponIDs,1024) && selector->WeaponMenuEnabledWeaponIDs.Count()==rows
        && valid(selector->LoadoutWeapons,1024))
        return {pc,panel,selector,handler->m_ChoiceData,true};
    return {};
}

struct WeaponResolver {
    Weak function;
    bool bind(const View& v, UClass* meta) {
        for (unsigned i=0;i<v.objects.Count();++i) {
            auto obj=v.objects.GetData()[i];
            if (!obj || obj->Class!=meta) continue;
            Name name{}, package{};
            if (!v.name(obj,name) || wcscmp(name.data(),L"SFXPlayerSquadLoadoutData") ||
                !v.name(obj->Outer,package) || wcscmp(package.data(),L"SFXGame")) continue;
            auto field=static_cast<UClass*>(obj)->Children;
            for (int j=0; j<512 && v.live(field); ++j,field=field->Next) {
                if (!v.name(field,name) || wcscmp(name.data(),L"FindWeaponClass") ||
                    !v.is(field,L"Core",L"Function",offsetof(UFunction,ParmsSize)+2)) continue;
                auto f=static_cast<UFunction*>(field);
                if (f->Outer!=obj || !(f->FunctionFlags & 0x2000) || f->ParmsSize!=16) return false;
                function.set(f);
                return true;
            }
        }
        return false;
    }
    UClass* find(const View& v,SFXName key) const {
        Name path{};
        if (!function.matches(v,function.value) || !v.name(key,path) || !wcscmp(path.data(),L"None")) return nullptr;
        auto f=static_cast<UFunction*>(function.value);
        auto owner=static_cast<UClass*>(f->Outer);
        if (!v.live(owner) || !v.live(owner->ClassDefaultObject,true) || owner->ClassDefaultObject->Class!=owner) return nullptr;
        USFXPlayerSquadLoadoutData_execFindWeaponClass_Parms args;
        args.WeaponClassName=key;
        owner->ClassDefaultObject->ProcessEvent(f,&args);
        return args.ReturnValue;
    }
};
ASFXWeapon* inventoryWeapon(const View& v,const Selection& s,UClass* c) {
    if (s.selector->CurrentPawn!=0) return nullptr;
    auto pawn=s.pc->Pawn;
    if (!v.is(pawn,L"Engine",L"Pawn",offsetof(APawn,Weapon)+8)) return nullptr;
    auto match=[&](AInventory* w) {return v.live(w) && w->Class==c && !w->bDeleteMe;};
    if (match(pawn->Weapon)) return static_cast<ASFXWeapon*>(pawn->Weapon);
    auto manager=pawn->InvManager;
    if (!v.is(manager,L"Engine",L"InventoryManager",offsetof(AInventoryManager,InventoryChain)+8)) return nullptr;
    auto item=manager->InventoryChain;
    for (int i=0;i<128 && v.is(item,L"Engine",L"Inventory",offsetof(AInventory,Inventory)+8);++i,item=item->Inventory)
        if (match(item)) return static_cast<ASFXWeapon*>(item);
    return nullptr;
}
void protection(const View& v,ASFXWeapon* w,Values& a) {
    int fire=first(w->WeaponFireTypes,static_cast<unsigned char>(255));
    UClass* type{};
    if (fire==0 || (fire==2 && !w->WeaponProjectiles.Count() &&
        v.is(w,L"SFXGameContent_Inventory",L"SFXWeapon_Shotgun",0,true))) type=first(w->InstantHitDamageTypes);
    if (fire==1) {
        auto p=first(w->WeaponProjectiles);
        if (v.live(p) && v.is(p->ClassDefaultObject,L"Engine",L"Projectile",offsetof(AProjectile,MyDamageType)+8,true))
            type=static_cast<AProjectile*>(p->ClassDefaultObject)->MyDamageType;
    }
    if (!v.live(type) || !v.is(type->ClassDefaultObject,L"SFXGame",L"SFXDamageType",0x110,true)) return;
    auto d=static_cast<USFXDamageType*>(type->ClassDefaultObject);
    float r[]={d->Resistance.Armour,d->Resistance.Shield,d->Resistance.Biotic};
    for (int i=0;i<3;++i) {
        if ((i==0 && d->bIgnoreArmor) || (i==1 && d->bIgnoreShields)) a.defenses[i]=L"Bypassed";
        else if (!(i==2 && d->bIgnoreShields) && !number(r[i]).empty()) {
            a.defenses[i]=L"×"+number(r[i]); a.multipliers[i]=r[i];
        }
    }
}
bool classNamed(const View& v,const UClass* cls,const wchar_t* package,const wchar_t* name) {
    Name actual{}, owner{};
    return v.name(cls,actual) && !wcscmp(actual.data(),name)
        && v.name(cls->Outer,owner) && !wcscmp(owner.data(),package);
}
const UClass* functionOwner(const View& v,const UClass* cls,const wchar_t* name) {
    for (int level=0;level<64 && v.live(cls);++level,cls=static_cast<const UClass*>(cls->SuperField)) {
        const auto* member=cls->Children;
        for (int i=0;i<1024 && v.live(member);++i,member=member->Next) {
            Name actual{};
            if (v.name(member,actual) && !wcscmp(actual.data(),name)
                && v.is(member,L"Core",L"Function",0)) return cls;
        }
    }
    return nullptr;
}
template<class T> std::optional<T> scalarProperty(const View& v,const ASFXWeapon& weapon,
        const wchar_t* key,const wchar_t* propertyClass) {
    const int size=weapon.Class->PropertySize;
    if (size<int(sizeof(T))) return {};
    auto property=weapon.Class->PropertyLink;
    for (int i=0;i<2048 && v.live(property);++i,property=property->PropertyLinkNext) {
        Name name{};
        if (!v.name(property,name) || wcscmp(name.data(),key)) continue;
        if (!v.is(property,L"Core",propertyClass,sizeof(UProperty)) || property->ArrayDim!=1
            || property->ElementSize!=sizeof(T) || property->Offset<0
            || property->Offset>size-int(sizeof(T))) return {};
        T result;
        std::memcpy(&result,reinterpret_cast<const unsigned char*>(&weapon)+property->Offset,sizeof(T));
        return result;
    }
    return {};
}
// Charged and pellet weapons need their own damage breakdown.
void shotDamage(const View& v,ASFXWeapon& weapon,const ASFXWeapon& defaults,Values& stats,
        std::optional<float> current,bool round) {
    constexpr auto inventory=L"SFXGameContent_Inventory";
    const auto fire=first(weapon.WeaponFireTypes,static_cast<unsigned char>(255));
    if (fire==1 && classNamed(v,functionOwner(v,weapon.Class,L"ProjectileFire"),
            L"SFXGameContentDLC_MCR_02",L"SFXWeapon_GethShotgun")
        && classNamed(v,first(weapon.WeaponProjectiles),
            L"SFXGameContentDLC_MCR_02",L"SFXProjectile_GethShotgun")) {
        const auto firstHit=scalarProperty<float>(v,weapon,L"FirstHitDamage",L"FloatProperty");
        const auto secondHit=scalarProperty<float>(v,weapon,L"SecondHitDamage",L"FloatProperty");
        const auto thirdHit=scalarProperty<float>(v,weapon,L"ThirdHitDamage",L"FloatProperty");
        const auto uncharged=scalarProperty<float>(v,weapon,L"InstantFireDamage",L"FloatProperty");
        if (firstHit && secondHit && thirdHit)
            plasmaDamage(stats,defaults.Damage.X,defaults.Damage.Y,current,{*firstHit,*secondHit,*thirdHit},uncharged,round);
        return;
    }
    if (fire==2 && !weapon.WeaponProjectiles.Count()
        && v.is(&weapon,inventory,L"SFXWeapon_Shotgun",sizeof(ASFXWeapon_Shotgun),true)) {
        const auto owner=functionOwner(v,weapon.Class,L"CustomFire");
        if (!classNamed(v,owner,inventory,L"SFXWeapon_Shotgun")
            && !classNamed(v,owner,L"SFXGameContentDLC_Tajfun17",L"SFXWeapon_Disciple")) return;
        const auto& spread=static_cast<const ASFXWeapon_Shotgun&>(weapon).PelletSpread;
        if (valid(spread,128) && spread.Count()>1) stats.pellets=spread.Count();
        return;
    }
    if (fire==0) {
        const auto owner=functionOwner(v,weapon.Class,L"FireAmmunition");
        const bool buck=classNamed(v,owner,L"SFXGameContentDLC_Tajfun3",L"SFXWeapon_Buck");
        if (buck) {
            // Buck launches its entire spread in one fire call. The configured
            // RateOfFire does not measure the rate of trigger pulls.
            stats.fireModeOnly=true;
            stats.delay.clear();
        }
        if (buck || classNamed(v,owner,inventory,L"SFXWeapon_HvyClcRifle")) {
            const auto count=scalarProperty<int>(v,weapon,L"PelletsCount",L"IntProperty");
            if (count && *count>1) stats.pellets=static_cast<unsigned>(*count);
        }
    }
}
void readFireMode(const View& v,const ASFXWeapon& weapon,Values& stats) {
    constexpr auto inventory=L"SFXGameContent_Inventory";
    // Check scripted firing before the base Particle Beam class or config flags.
    constexpr struct {
        const wchar_t* package;
        const wchar_t* name;
        const wchar_t* mode;
        bool modeOnly;
    } scripted[]={
        {L"SFXGameContentDLC_CER_Arc",L"SFXHeavyWeapon_ArcProjector",L"Charge shot",true},
        {L"SFXGameContentDLC_HEN_VT",L"SFXHeavyWeapon_FlameThrower_Player",L"Continuous stream",true},
        {inventory,L"SFXHeavyWeapon_FreezeGun",L"Charge / release",true},
        {inventory,L"SFXHeavyWeapon_NukeLauncher",L"Charge shot",true},
        {L"SFXGameContentDLC_PRE_Terminus",L"SFXHeavyWeapon_Blackstorm",L"Charge shot",true},
        {L"SFXGameContentDLC_MCR_02",L"SFXWeapon_GethShotgun",L"Tap / charge",true},
        {L"SFXGameContentDLC_Tajfun14",L"SFXWeapon_GethSMG",L"Spin-up auto",true},
        {L"SFXGameContentDLC_Tajfun20",L"SFXHeavyWeapon_Typhoon",L"Spin-up auto",true},
        {inventory,L"SFXHeavyWeapon_ParticleBeam",L"Continuous beam",false},
    };
    for (const auto& entry : scripted) {
        if (v.is(&weapon,entry.package,entry.name,0,true)) {
            stats.mode=entry.mode;
            stats.fireModeOnly=entry.modeOnly;
            return;
        }
    }
    stats.mode=fireMode(weapon.BurstRounds,weapon.BurstRefireTime,weapon.bIsAutomatic);
    if (weapon.BurstRounds>1 && weapon.BurstRefireTime>0) {
        auto duration=number(weapon.BurstRefireTime);
        if (!duration.empty()) stats.delay=duration+L" s";
    }
}
Values readValues(const View& v,ASFXWeapon* w,ASFXWeapon* live,unsigned display) {
    Values a;
    auto resolved=[live](const FScaledFloat& base,FScaledFloat ASFXWeapon::*member) {
        if (live && !number((live->*member).Value).empty()) return number((live->*member).Value);
        return range(base.X,base.Y);
    };
    const bool roundDamage=(display & RoundDamage)!=0, roundRpm=(display & RoundRpm)!=0;
    a.damage=range(w->Damage.X,w->Damage.Y,roundDamage);
    if (live && number(live->Damage.Value)!=range(w->Damage.X,w->Damage.Y))
        a.current=number(live->Damage.Value,roundDamage);
    a.magazine=resolved(w->MagSize,&ASFXWeapon::MagSize);
    a.reserve=resolved(w->MaxSpareAmmo,&ASFXWeapon::MaxSpareAmmo);
    auto x=live?live:w;
    readFireMode(v,*x,a);
    a.hipSpread=live ? range(x->MinAimError.Value,x->MaxAimError.Value) : range(w->MinAimError.X,w->MaxAimError.X);
    a.aimSpread=live ? range(x->MinZoomAimError.Value,x->MaxZoomAimError.Value) : range(w->MinZoomAimError.X,w->MaxZoomAimError.X);
    a.hipRecoil=resolved(w->Recoil,&ASFXWeapon::Recoil);
    a.aimRecoil=resolved(w->ZoomRecoil,&ASFXWeapon::ZoomRecoil);
    shotDamage(v,*x,*w,a,live ? std::optional<float>(live->Damage.Value) : std::nullopt,roundDamage);
    const auto endpoints=[live](const FScaledFloat& base,const FScaledFloat& resolved) {
        if (live && !number(resolved.Value).empty())
            return std::array<float,2>{resolved.Value,resolved.Value};
        return std::array<float,2>{base.X,base.Y};
    };
    const auto rate=endpoints(w->RateOfFire,x->RateOfFire);
    const auto reserve=endpoints(w->MaxSpareAmmo,x->MaxSpareAmmo);
    a.rate=range(rate[0],rate[1],roundRpm);
    if (v.is(x,L"SFXGameContentDLC_Tajfun20",L"SFXHeavyWeapon_Typhoon",0,true)) {
        const auto peak=scalarProperty<float>(v,*x,L"HighFireRate",L"FloatProperty");
        if (peak && *peak>0 && !number(*peak).empty()) {
            a.rate=number(*peak,roundRpm);
            a.peakRate=true;
            a.fireModeOnly=false;
        }
    }
    applyFireTiming(a,{rate,endpoints(w->MagSize,x->MagSize),
        x->AmmoPerShot,x->MinRefireTime,x->BurstRounds,x->BurstRefireTime,
        x->ReloadSuccessDuration,x->ReloadFailureDuration,reserve[0]>0 && reserve[1]>0,roundRpm});
    protection(v,w,a);
    return a;
}

void cardFrame(const Panel& p,const wstring& target,float left,float right,float top,float bottom) {
    const float bevel=std::min({7.f,(right-left)*.25f,(bottom-top)*.25f});
    p.call(target+L".lineStyle",{.8f,float(0xB97743),88.f});
    p.call(target+L".beginFill",{float(0xBA713C),10.f});
    p.call(target+L".moveTo",{left+bevel,top});
    p.call(target+L".lineTo",{right-bevel,top});
    p.call(target+L".lineTo",{right,top+bevel});
    p.call(target+L".lineTo",{right,bottom-bevel});
    p.call(target+L".lineTo",{right-bevel,bottom});
    p.call(target+L".lineTo",{left+bevel,bottom});
    p.call(target+L".lineTo",{left,bottom-bevel});
    p.call(target+L".lineTo",{left,top+bevel});
    p.call(target+L".lineTo",{left+bevel,top});
    p.call(target+L".endFill");
}
void removeCardClip(const Panel& p,const wstring& target) {
    p.call(target+L".swapDepths",{privateDepth});
    p.call(target+L".removeMovieClip");
}
float textFieldHeight(const Panel& p,const wstring& textField) {
    // autoSize includes the text field gutters; textHeight omits them.
    const float height=p.real(textField+L"._height");
    if (std::isfinite(height) && height>0) return height;
    const float content=p.real(textField+L".textHeight");
    return std::isfinite(content) && content>0 ? content+4 : 0;
}
struct Drawing {
    Layout text;
    Values stats;
    std::array<float,4> edges{};
    float y{std::numeric_limits<float>::lowest()};
    void follow(const Panel& p) {
        const float offset=p.real(fieldY);
        if (std::isfinite(offset) && offset!=y) {
            p.setReal(clipY,offset);
            y=offset;
        }
    }
    void paint(const Panel& p,float x) const {
        auto style=[&](float width,int color,float alpha){
            p.call(clip+L".lineStyle",{width,float(color),alpha});
        };
        auto line=[&](float x0,float y0,float x1,float y1) {
            p.call(clip+L".moveTo",{x+x0,y0});
            p.call(clip+L".lineTo",{x+x1,y1});
        };
        auto box=[&](float left,float right,int row) {
            cardFrame(p,clip,x+left,x+right,edges[row]+1,edges[row+1]-2);
        };
        const float c=text.column,w=text.width;
        for (int j=0;j<3;++j) box(j*c+1,j==2?w-2:(j+1)*c-3,0);
        box(1,w-2,1); box(1,w-2,2);
        const float tierTop=edges[1]+2;
        const float tierBottom=edges[2]-3;
        const float baseline=tierTop+(tierBottom-tierTop)*.73f;
        float scale=2;
        for (const auto& m:stats.multipliers) if (m) scale=std::max(scale,*m);
        constexpr int colors[]={0xFFD267,0x82D5FF,0xD3A4F0};
        for (int j=0;j<3;++j) if (stats.multipliers[j]) {
            const float start=text.protectionLeft+j*text.protectionColumn+7;
            const float width=text.protectionColumn*.52f;
            style(2.5f,0x72503E,90); line(start,baseline,start+width,baseline);
            if (*stats.multipliers[j]>0) {
                style(2.5f,colors[j],100); line(start,baseline,start+width*(*stats.multipliers[j]/scale),baseline);
            }
            style(.7f,0xFFEBD2,95); line(start+width/scale,baseline-2,start+width/scale,baseline+2);
        }
    }
};
struct ArmorSession {
    Weak panel;
    Panel api;
    bool bound{}, decorated{};
    ULONGLONG nextTextCheck{};
    float y{std::numeric_limits<float>::lowest()};
    wstring seen, original;
};
ArmorSession armor;
// The Personalization movie places infoText directly on its root timeline.
const wstring armorField=L"infoText.detailText";
const wstring armorTextField=armorField+L".text";
const wstring armorFieldY=armorField+L"._y";
const wstring armorClip=L"infoText.udsArmorCard";
const wstring armorClipY=armorClip+L"._y";
// infoText: native Mask at depth 3 covers 4–6. detailText is at depth 5.
constexpr float armorBackgroundDepth=4.f-16384.f;

void updateArmor(const View& v,UBioSFPanel* panel,bool enabled,ULONGLONG now) {
    auto& p=armor.api;
    if (!enabled) {
        if (armor.panel.matches(v,panel)) {
            if (armor.decorated) removeCardClip(p,armorClip);
            if (!armor.original.empty() && p.string(armorTextField)==armor.seen) {
                const auto html=armorTextHtml(armor.original);
                p.call(L"SetInfoText",{html.c_str()});
            }
        }
        armor={};
        return;
    }
    if (!armor.panel.matches(v,panel)) {
        armor={};
        armor.panel.set(panel);
        p.object=panel;
        armor.bound=p.bind(v);
        if (armor.bound && p.exists(armorClip+L"._x")) removeCardClip(p,armorClip);
    }
    if (armor.decorated) {
        const float y=p.real(armorFieldY);
        if (std::isfinite(y) && y!=armor.y) {
            p.setReal(armorClipY,y);
            armor.y=y;
        }
    }
    if (now<armor.nextTextCheck) return;
    armor.nextTextCheck=now+32;
    if (!armor.bound || !p.exists(armorTextField)) return;
    auto text=p.string(armorTextField);
    if (text==armor.seen) return;
    if (armor.decorated) {
        removeCardClip(p,armorClip);
        armor.decorated=false;
    }
    armor.seen=text;
    armor.original.clear();
    const auto ordered=splitArmorDescription(text);
    if (ordered.bonuses.empty()) return;
    const auto title=ordered.title.empty() ? L"" : armorTextHtml(ordered.title)+L"<br>";
    const auto bonuses=title+L"<font size='5'>&nbsp;<br></font><textformat leftmargin='7'>"
        L"<font color='#FFE1B0'>"+armorTextHtml(ordered.bonuses)+L"</font><br></textformat>";
    const auto html=ordered.lore.empty() ? bonuses : bonuses+L"<br>"+armorTextHtml(ordered.lore);
    const float width=p.real(armorField+L"._width");
    const float maskHeight=p.real(L"infoText.Mask._height");
    const bool canDraw=std::isfinite(width) && width>=100 && width<=1600
        && std::isfinite(maskHeight) && maskHeight>=25;
    float top=2, bottom=0;
    if (canDraw) {
        if (!title.empty()) {
            p.call(L"SetInfoText",{title.c_str()});
            top=textFieldHeight(p,armorField)+2;
        }
        p.call(L"SetInfoText",{bonuses.c_str()});
        bottom=textFieldHeight(p,armorField)+4;
    }
    p.call(L"SetInfoText",{html.c_str()});
    auto updated=p.string(armorTextField);
    if (updated.empty()) return;
    armor.seen=std::move(updated);
    armor.original=std::move(text);
    if (!canDraw || bottom<=top+4) return;

    p.call(L"infoText.createEmptyMovieClip",{L"udsArmorCard",privateDepth});
    armor.decorated=p.exists(armorClip+L"._x");
    if (armor.decorated) {
        p.call(armorClip+L".swapDepths",{armorBackgroundDepth});
        const float x=p.real(armorField+L"._x");
        armor.y=p.real(armorFieldY);
        if (std::isfinite(x) && std::isfinite(armor.y)) {
            p.setReal(armorClipY,armor.y);
            cardFrame(p,armorClip,x+1,x+width-3,top,bottom);
        } else {
            removeCardClip(p,armorClip);
            armor.decorated=false;
        }
    }
}
struct Session {
    Weak panel, data;
    Panel api;
    WeaponResolver resolver;
    Drawing drawing;
    int row{-1};
    bool decorated{}, formatted{};
    unsigned display{};
    wstring original;
};
Session session;
wstring entryPath(int row) {
    return L"ChoiceGuiInstance.vList.listHolder.item"+std::to_wstring(row)+L".data.choiceDescription";
}
void clearRow(Session& s,bool restore) {
    if (s.decorated) removeCardClip(s.api,clip);
    if (restore && s.formatted && s.api.get<int>(Integer,selected)==s.row &&
        s.api.string(entryPath(s.row))==s.original)
        s.api.description(s.original);
    s.formatted=false; s.decorated=false; s.row=-1; s.original.clear();
}
void render(Session& s,const View& v,const Selection& sel,int index,float width) {
    auto& p=s.api;
    UClass* c{};
    if (sel.slots) {
        const int slot=sel.selector->WeaponMenuEnabledWeaponIDs.GetData()[index];
        if (slot>=0 && slot<6 && unsigned(slot)<sel.selector->LoadoutWeapons.Count())
            c=sel.selector->LoadoutWeapons.GetData()[slot];
    } else {
        c=s.resolver.find(v,sel.selector->SubMenuEnabledWeapons.GetData()[index].ClassName);
    }
    if (!v.live(c) || c->Class!=sel.panel->Class->Class) return;
    auto w=static_cast<ASFXWeapon*>(c->ClassDefaultObject);
    if (!v.is(w,L"SFXGame",L"SFXWeapon",0x96c,true) || w->Class!=c) return;
    s.original=p.string(entryPath(index));
    if (s.original.empty()) {
        const auto& description=sel.data->lstChoices.GetData()[index].sChoiceDescription;
        if (description.Length() && description.Length()<=description.Capacity() && description.Length()<=65536)
            s.original.assign(description.Chars(),description.Length());
    }
    if (s.original.empty()) {
        s.row=-1; // Retry when the native description becomes available.
        return;
    }
    auto& d=s.drawing;
    d={};
    d.stats=readValues(v,w,inventoryWeapon(v,sel,c),s.display);
    d.text=layout(d.stats,width,s.original,s.display);
    auto& l=d.text;
    wstring html;
    // Measure cumulative groups using the loaded movie's own font and scaling.
    const wstring* groups[]={&l.title,&l.top,&l.protection,&l.handling};
    const float lineHeight=p.real(wstring(widget)+L".stepHeight");
    const float padding=std::isfinite(lineHeight) && lineHeight>0 ? std::clamp(lineHeight*.32f,4.f,12.f) : 6.f;
    bool measured=true;
    for (int i=0;i<4;++i) {
        html+=*groups[i];
        if (!html.empty()) {
            // SetDescription is also used by the native selection callback. It
            // updates autoSize before we read the live font metrics.
            p.description(html);
            const float height=textFieldHeight(p,field);
            if (height<=0) measured=false;
            d.edges[i]=height+padding;
        }
    }
    p.description(html+L"<br>"+l.lore);
    s.formatted=true;
    if (!measured) return;
    const float maskHeight=p.real(wstring(widget)+L".Mask._height");
    if (!std::isfinite(maskHeight) || maskHeight<30) return;
    for (size_t i=1;i<d.edges.size();++i) {
        if (!std::isfinite(d.edges[i]) || d.edges[i]<=d.edges[i-1]) return;
    }
    p.call(wstring(widget)+L".createEmptyMovieClip",{L"udsWeaponCards",privateDepth});
    s.decorated=p.exists(clip+L"._x");
    if (s.decorated) {
        p.call(clip+L".swapDepths",{backgroundDepth});
        d.paint(p,p.real(field+L"._x"));
    }
}

// Drop the old panel binding when the selector changes.
void tickMenu(Runtime runtime,const UGameEngine* engine,bool enabled,unsigned display) {
    if (!GMalloc || !*GMalloc || !runtime.objects || !runtime.pools) return;
    static ULONGLONG next{};
    auto now=GetTickCount64();
    if (enabled && now<next) return;
    auto& s=session;
    if (!enabled && !s.panel.value && !armor.panel.value) return;
    View v{*static_cast<const TArray<UObject*>*>(runtime.objects),static_cast<const SFXNameEntry* const*>(runtime.pools)};
    if (!valid(v.objects,8000000)) return;
    auto sel=active(v,engine);
    if (sel.appearance) {
        s={};
        next=now;
        updateArmor(v,sel.panel,enabled,now);
        return;
    }
    if (armor.panel.value) armor={};
    if (!enabled) {
        if (s.panel.matches(v,sel.panel) && s.data.matches(v,sel.data)) clearRow(s,true);
        s={};
        return;
    }
    next=sel.panel? now : now+160;
    if (!s.panel.matches(v,sel.panel) || !s.data.matches(v,sel.data)) {
        s={};
        if (!sel.panel) return;
        s.api.object=sel.panel;
        s.panel.set(sel.panel); s.data.set(sel.data);
        if (!s.api.bind(v) || (!sel.slots && !s.resolver.bind(v,sel.panel->Class->Class))) return;
        if (s.api.exists(clip+L"._x")) removeCardClip(s.api,clip);
    }
    if (!sel.panel || (!sel.slots && !s.resolver.function.value)) return;
    auto& p=s.api;
    if (!p.exists(selected) || !p.exists(field+L"._width")) return;
    int index=p.get<int>(Integer,selected);
    if (index<0 || static_cast<unsigned>(index)>=sel.data->lstChoices.Count()) {
        if (s.row>=0) clearRow(s,false);
        return;
    }
    float width=p.real(field+L"._width");
    if (!std::isfinite(width) || width<200 || width>1600) return;
    if (s.row!=index || s.display!=display || (s.formatted && std::abs(width-s.drawing.text.width)>1)) {
        clearRow(s,false);
        s.row=index;
        s.display=display;
        render(s,v,sel,index,width);
    }
    if (s.decorated) s.drawing.follow(p);
}
}
void bindMenuAllocator(const void* slot) noexcept {
    GMalloc=static_cast<FMallocLike**>(const_cast<void*>(slot));
}
void updateCards(Runtime runtime,const void* engine,bool enabled,unsigned display) noexcept {
    try { tickMenu(runtime,static_cast<const UGameEngine*>(engine),enabled,display); }
    catch (const std::exception&) {} // Keep the game tick running if card formatting fails.
}
}
