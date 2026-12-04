#include "Diagnostics.hpp"
#ifdef SDK_TARGET_LE2
#include "ArmorText.hpp"
#include "WeaponStats.hpp"
#include "MenuCards.hpp"
#include "LE2Cards.hpp"
#else
#include "LE3AttachmentEffects.hpp"
#endif
#include "TargetSDK.hpp"
#include <deque>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool value,const char* message) { if (!value) throw std::runtime_error(message); }
template<class T> void put(void* base,size_t offset,T value) {
    std::memcpy(static_cast<BYTE*>(base)+offset,&value,sizeof value);
}
struct Array { void* data; int count, capacity; };
struct Fixture {
    std::deque<std::vector<BYTE>> storage;
    std::vector<void*> slots{nullptr};
    std::array<BYTE,8192> pool{};
    std::array<void*,8> pools{pool.data()};
    size_t nextName{};
    Array objects{};
    void* playerSlot{};
    void* weapon{};
    void* pawn{};
    void* engine{};
    void* weaponClass{};
    void* make(const char* name,size_t size = sizeof(UClass),void* owner=nullptr,void* parent=nullptr) {
        auto* obj = storage.emplace_back(size).data();
        put(obj,offsetof(UObject,ObjectInternalInteger),int(slots.size()));
        slots.push_back(obj);
        const size_t len = std::strlen(name);
        auto* entry = reinterpret_cast<SFXNameEntry*>(pool.data()+nextName);
        entry->Index.Length = static_cast<DWORD>(len);
        std::memcpy(entry->AnsiName,name,len+1);
        SFXName key{}; key.Offset=static_cast<DWORD>(nextName);
        nextName += offsetof(SFXNameEntry,AnsiName)+len+1;
        put(obj,offsetof(UObject,Name),key);
        put(obj,offsetof(UObject,Outer),owner);
        put(obj,offsetof(UField,SuperField),parent);
        return obj;
    }
    void* instance(const char* type, size_t size,void* package) {
        auto* cls = make(type,sizeof(UClass),package);
        put(cls,offsetof(UStruct,PropertySize),int(size));
        auto* obj=make("Instance",size);
        put(obj,offsetof(UObject,Class),cls);
        return obj;
    }
    Fixture() {
        auto* eng = make("Engine"), *sfx=make("SFXGame"), *mod=make("CustomInventory");
        engine=instance("GameEngine",sizeof(UGameEngine),eng);
        playerSlot=instance("LocalPlayer",sizeof(ULocalPlayer),eng);
        auto* pc=instance("PlayerController",sizeof(APlayerController),eng);
        pawn=instance("Pawn",sizeof(APawn),eng);
        auto* base=make("SFXWeapon",sizeof(UClass),sfx);
        weaponClass=make("CustomRifle",sizeof(UClass),mod,base);
        put(weaponClass,offsetof(UStruct,PropertySize),int(sizeof(ASFXWeapon)));
        weapon=make("EquippedRifle",sizeof(ASFXWeapon));
        put(weapon,offsetof(UObject,Class),weaponClass);
        put(engine,offsetof(UEngine,GamePlayers),Array{&playerSlot,1,1});
        put(playerSlot,offsetof(UPlayer,Actor),pc);
        put(pc,offsetof(AController,Pawn),pawn);
        put(pawn,offsetof(APawn,Weapon),weapon);
        objects={slots.data(),int(slots.size()),int(slots.size())};
    }
    uds::Snapshot capture() { return uds::capture({&objects,pools.data()},engine); }
};

#ifdef SDK_TARGET_LE2
void checkWeaponStats() {
    uds::Snapshot sample;
    check(!uds::normalizeWeaponStats(sample), "unknown weapon has no stats");
    sample.state = uds::State::Equipped;
    sample.damage = {36.8f, 36.8f, 44.16f, 1.2f, 0, 100};
    sample.magazine = {360, 360, 467.99997f, 1.3f, 0, 100};
    sample.reserve = {25, 96, 36, 1, 15, 100};
    sample.rate = {1200, 1200, 1200, 1, 0, 100};
    sample.reloadSuccess = 1.37f;
    sample.burstRounds = 1;
    sample.burstRefire = 999;

    const auto stats = uds::normalizeWeaponStats(sample).value();
    check(stats.damage.base == 36.8f && stats.damage.resolved == 44.16f
        && stats.damage.staticMultiplier == 1.2f, "separate damage base, value and modifier");
    check(stats.magazineCapacity.base == 360 && stats.magazineCapacity.resolved == 467.99997f,
        "preserve stored capacity without rounding");
    check(!stats.reserveCapacity.base && stats.reserveCapacity.configuredX == 25
        && stats.reserveCapacity.configuredY == 96 && stats.reserveCapacity.resolved == 36,
        "variable endpoints are not a fixed base");
    check(stats.nominalFireIntervalSeconds == 0.05f, "nominal interval");
    check(stats.quickReloadSuccessSeconds == 1.37f && !stats.quickReloadFailureSeconds,
        "keep reload paths separate and omit zero duration");
    check(stats.configuredBurstRounds == 1 && !stats.configuredBurstRefireSeconds,
        "omit refire timing for single-round setting");

    sample.damage.value = std::numeric_limits<float>::quiet_NaN();
    sample.rate.value = 0;
    sample.burstRounds = 3;
    sample.burstRefire = 0.35f;
    const auto changed = uds::normalizeWeaponStats(sample).value();
    check(!changed.damage.resolved && changed.damage.base == 36.8f
        && !changed.nominalFireIntervalSeconds, "invalid values do not fabricate results");
    check(changed.configuredBurstRounds == 3 && changed.configuredBurstRefireSeconds == 0.35f,
        "configured burst attributes");
    const auto json = uds::snapshotJson(sample);
    check(json.find("\"fields\":{\"Damage\"") != std::string::npos
        && json.find("\"stats\":{\"damage\":{\"configuredX\":36.8,\"configuredY\":36.8,\"base\":36.8,\"resolved\":null")
            != std::string::npos
        && json.find("\"nominalFireIntervalSeconds\":null") != std::string::npos, "additive stats JSON");
}
#endif
}
int main() {
    try {
        Fixture f;
        put(f.weapon,offsetof(ASFXWeapon,Damage)+offsetof(FScaledFloat,X),10.8f);
        auto first=f.capture();
        check(first.state==uds::State::Equipped && first.damage.x==10.8f,"equipped subclass");
        check(std::wstring(first.package.data())==L"CustomInventory","package identity");
        put(f.weapon,offsetof(ASFXWeapon,Damage)+offsetof(FScaledFloat,X),14.2f);
        check(f.capture().damage.x==14.2f && first.damage.x==10.8f,"fresh independent snapshots");
        put(f.weapon,offsetof(ASFXWeapon,AmmoPerShot),std::numeric_limits<float>::quiet_NaN());
        check(uds::snapshotJson(f.capture()).find("\"AmmoPerShot\":null")!=std::string::npos,"finite-only JSON");
        put(f.weapon,offsetof(UObject,ObjectFlags),0x2000000000000000ULL);
        check(f.capture().state==uds::State::Invalid,"pending kill");
        put(f.weapon,offsetof(UObject,ObjectFlags),0ULL);
        put(f.weaponClass,offsetof(UField,SuperField),f.weaponClass);
        check(f.capture().state==uds::State::Unsupported,"cycle bounded");
        put(f.pawn,offsetof(APawn,Weapon),static_cast<void*>(nullptr));
        check(f.capture().state==uds::State::NoWeapon,"no equipped weapon");
        put(f.engine,offsetof(UEngine,GamePlayers),Array{nullptr,0,0});
        check(f.capture().state==uds::State::NoPlayer,"empty local players");
        put(f.engine,offsetof(UEngine,GamePlayers),Array{nullptr,2,1});
        check(f.capture().state==uds::State::Invalid,"corrupt player count");
        check(uds::capture({&f.objects,f.pools.data()},reinterpret_cast<void*>(1)).state==uds::State::Invalid,"bad engine address");
        auto ini=uds::parseSettings("[General]\nEnabled=false\n[Diagnostics]\nAutoCapture=true\n");
        check(ini && !ini->enabled && ini->automatic && ini->display==uds::defaultDisplay
            && ini->hotkey==11,"legacy INI defaults to F11");
#ifdef SDK_TARGET_LE2
        const auto settingsOnly=uds::parseSettings("[General]\nEnabled=true\n[Display]\nSettingsHotkey=F8");
        check(settingsOnly && settingsOnly->hotkey==8,"LE2 settings no longer require diagnostics or reserve F8");
        check(uds::parseSettings("[General]\nEnabled=true\n[Diagnostics]\nAutoCapture=ignored\nMenuTiming=ignored").has_value(),
            "ignore retired LE2 settings in existing INIs");
#else
        const auto releaseIni=uds::parseSettings("[General]\nEnabled=true\n[Display]\nSettingsHotkey=F11\nRoundRPM=true\nRoundDamage=true\nShowRPMWithReload=true\nShowRPMInMag=true\n");
        check(releaseIni && releaseIni->enabled && releaseIni->hotkey==11
            && (releaseIni->display & uds::RoundDamage),"LE3 accepts the shipped release INI");
        const auto disabled=uds::parseSettings("[General]\nEnabled=false");
        check(disabled && !disabled->enabled,"LE3 allows explicit disable without diagnostic settings");
        const auto manual=uds::parseSettings("[General]\nEnabled=true\n[Diagnostics]\nAutoCapture=false");
        check(manual && !manual->automatic,"LE3 honors the optional auto capture switch");
#endif
        check(!uds::parseSettings("[General]\nEnabled=maybe\n[Diagnostics]\nAutoCapture=true"),"invalid INI");
        const std::string originalIni="\xEF\xBB\xBF[General]\r\nEnabled=false\r\n[Display]\r\n; keep comment\r\n"
            "RoundRPM = true  \r\nCustom=keep\r\n[Diagnostics]\r\nAutoCapture=true";
        const auto edited=uds::updateDisplayIni(originalIni,uds::RoundDamage|uds::ShowReloadRpm,
            uds::RoundRpm|uds::RoundDamage|uds::ShowMagazineRpm);
        const auto displayIni=uds::parseSettings(edited);
        check(displayIni && !displayIni->enabled && displayIni->automatic
            && displayIni->display==(uds::RoundDamage|uds::ShowReloadRpm)
            && edited.starts_with("\xEF\xBB\xBF[General]") && edited.ends_with("AutoCapture=true")
            && edited.find("; keep comment\r\nRoundRPM = false  \r\nCustom=keep\r\n")!=std::string::npos,
            "save only changed display keys and preserve the rest of the INI");
        const auto migrated=uds::parseSettings(uds::updateDisplayIni(
            "[General]\nEnabled=true\n[Diagnostics]\nAutoCapture=false",uds::RoundDamage,uds::displayMask));
        check(migrated && migrated->display==uds::RoundDamage,"add the display section to a legacy INI");
        const auto rebound=uds::updateDisplayIni(originalIni,0,0,10);
        const auto saveHotkey=uds::parseSettings(rebound);
        check(saveHotkey && saveHotkey->hotkey==10 && saveHotkey->display==uds::defaultDisplay
            && rebound.find("RoundRPM = true  \r\nCustom=keep\r\nSettingsHotkey=F10\r\n[Diagnostics]")!=std::string::npos,
            "save the shortcut while preserving untouched display settings and INI formatting");
        const auto replaceHotkey=uds::updateDisplayIni(rebound,0,0,12);
        const auto rereadHotkey=uds::parseSettings(replaceHotkey);
        check(rereadHotkey && rereadHotkey->hotkey==12 && replaceHotkey.find("SettingsHotkey=F10")==std::string::npos,
            "replace the existing shortcut without duplicating it");
#ifdef SDK_TARGET_LE2
        checkWeaponStats();
        const auto armor=uds::splitArmorDescription(
            L"Armor piece\r\n\r\nA protective mesh made for rescue crews.\r\n\r\nIncreases health by 10%.");
        check(armor.title==L"Armor piece" && armor.bonuses==L"Increases health by 10%."
            && armor.lore==L"A protective mesh made for rescue crews.","separate armor title, bonuses and lore");
        const auto previous=uds::splitArmorDescription(armor.title+L"\n\n"+armor.bonuses+L"\n\n"+armor.lore);
        check(previous.title==armor.title && previous.bonuses==armor.bonuses && previous.lore==armor.lore,
            "find the same bonus after returning to an already reordered description");
        const auto suit=uds::splitArmorDescription(
            L"A heavy suit built for extreme environments.\n\nShields +5%\nStorm Speed +10%");
        check(suit.title.empty() && suit.bonuses==L"Shields +5%\nStorm Speed +10%"
            && suit.lore==L"A heavy suit built for extreme environments.","keep multiple effects in one card");
        check(uds::splitArmorDescription(L"Outfit\n\nMade from 80% synthetic fabrics.").bonuses.empty(),
            "a percentage in descriptive text is not a bonus");
        check(uds::armorTextHtml(L"A & B\r\n<test>")==L"A &amp; B<br>&lt;test&gt;","escape armor text for the native movie");
        auto* panelFixture=static_cast<UBioSFPanel*>(f.make("Panel",sizeof(UBioSFPanel)));
        panelFixture->IsVisible=true;
        panelFixture->bInitialized=true;
        check(!uds::menuMovieReady(*panelFixture),"visible panel whose movie was released");
        panelFixture->MovieResource.Dummy2=panelFixture;
        check(uds::menuMovieReady(*panelFixture),"initialized movie may receive calls");
        panelFixture->bToBeRemoved=true;
        check(!uds::menuMovieReady(*panelFixture),"closing panel must never receive a movie call");
        check(uds::cards::fireMode(1,999,true)==L"Semi-auto","Halberd held-trigger lockout");
        check(uds::cards::fireMode(1,999.9f,true)==L"Semi-auto","long held-trigger lockout variant");
        check(uds::cards::fireMode(1,.109f,true)==L"Auto","one-round automatic configuration");
        check(uds::cards::fireMode(3,.35f,true)==L"3-round burst","Hornet burst");
        check(uds::cards::fireMode(3,0,true)==L"Auto","Tempest has a stored count with no burst timer");
        uds::cards::Values cards;
        cards.damage=L"65.52"; cards.current=L"78.62";
        cards.rate=L"750"; cards.magazine=L"12"; cards.reserve=L"144";
        auto panel=uds::cards::layout(cards,432,L"Halberd<br><br><textformat tabstops='[178]'><font color='#FFAC92'><b>DAMAGE</b></font><br></textformat><br>Native lore");
        check(panel.title==L"Halberd<br>" && panel.lore==L"Native lore","preserve native lore with the earlier merge");
        check(panel.top.find(L"Current 78.62")!=std::wstring::npos && panel.top.find(L"face=")==std::wstring::npos,
            "current damage and native font");
        check(panel.protection.find(L"×1")==std::wstring::npos,"unknown protection stays unknown");
        for (float width : {330.f,432.f}) {
            const auto top=uds::cards::layout(cards,width,L"Halberd<br>Lore").top;
            const auto damage=top.find(L">65.52<");
            const auto rate=top.find(L">750<",damage);
            const auto mag=top.find(L">12<",rate);
            const auto reserves=top.find(L" / 144<",mag);
            check(top.find(L"MAG / RESERVES")!=std::wstring::npos && reserves<top.find(L"<br>",damage),
                "damage, rate, magazine and reserves share one numerical row");
        }
        cards.pellets=8;
        cards.damage=L"56.5"; cards.current=L"67.8";
        const auto shotgun=uds::cards::layout(cards,432,L"Claymore<br>Lore");
        check(shotgun.top.find(L" ×8")!=std::wstring::npos &&
            shotgun.top.find(L"Current 67.8 ×8")!=std::wstring::npos,"pellet formula also applies to current damage");
        check(shotgun.handling.find(L"AMMUNITION")==std::wstring::npos &&
            shotgun.handling.find(L"RELOAD")==std::wstring::npos &&
            shotgun.handling.find(L"AMMO / SHOT")==std::wstring::npos &&
            shotgun.handling.find(L"RECOIL")!=std::wstring::npos,"full-width accuracy table");

        uds::cards::Values plasma;
        uds::cards::plasmaDamage(plasma,347.77f,347.77f,417.324f,{1.f,.3f,.3f},.45f);
        const auto charged=uds::cards::layout(plasma,432,L"Geth Plasma Shotgun<br>Lore");
        check(plasma.damage==L"556.43" && plasma.uncharged==L"250.39" && plasma.current==L"667.72"
            && plasma.unchargedCurrent==L"300.47","charge and unequal same-target projectile damage");
        const auto chargedCurrent=charged.top.find(L"Current 667.72");
        const auto uncharged=charged.top.find(L"Uncharged 250.39");
        const auto unchargedCurrent=charged.top.find(L"Current 300.47");
        check(charged.top.find(L"CHARGED DAMAGE")<chargedCurrent
            && chargedCurrent<uncharged && uncharged<unchargedCurrent && unchargedCurrent!=std::wstring::npos,
            "current damage stays under its charge state");
        cards.mode=L"Semi-auto";
        cards.rate=L"33000";
        const auto rawBuck=cards;
        uds::cards::applyFireTiming(cards,{{33000,33000},{1,1},1,0,1,.5f,0,0,true});
        const auto buck=uds::cards::layout(cards,432,L"Buck<br>Lore");
        check(buck.top.find(L"FIRE MODE")!=std::wstring::npos && buck.top.find(L"Single shot")!=std::wstring::npos
            && buck.top.find(L"33000")==std::wstring::npos && buck.top.find(L"RPM")==std::wstring::npos,
            "single-shot card with unknown reload time shows only its fire mode");
        cards=rawBuck;
        uds::cards::applyFireTiming(cards,{{33000,33000},{1,1},1,0,1,.5f,2.1f,2.1f,true});
        const auto reloadedBuck=uds::cards::layout(cards,432,L"Buck<br>Lore");
        check(cards.rate==L"28.57" && reloadedBuck.top.find(L"WITH RELOAD")!=std::wstring::npos
            && reloadedBuck.top.find(L"Reload cycle 2.1 s")!=std::wstring::npos
            && reloadedBuck.top.find(L"Single shot")!=std::wstring::npos
            && reloadedBuck.top.find(L"IN MAG ")==std::wstring::npos,"Buck shows only the rate with reload");
        uds::cards::Values mantis;
        mantis.mode=L"Semi-auto";
        uds::cards::applyFireTiming(mantis,{{210,210},{1.3f,1.3f},1,0,1,0,1.5f,2.1f,true});
        check(mantis.rate==L"40" && mantis.mode==L"Single shot" && mantis.reloadCycle==L"1.5 s",
            "Mantis uses the fastest reload even when its capacity has a fraction");
        uds::cards::Values widow;
        widow.mode=L"Semi-auto";
        uds::cards::applyFireTiming(widow,{{65,65},{3,3},1,0,1,1.5f,2,2,true});
        check(widow.rate==L"46.8" && widow.rateInMagazine==L"65" && widow.interval==L"0.92 s"
            && widow.mode==L"Semi-auto","Black Widow shows the firing rate with and without reloads");
        uds::cards::Values avenger;
        avenger.mode=L"Auto";
        uds::cards::applyFireTiming(avenger,{{850,850},{40,40},1,0,1,0,1,1,true});
        const auto autoCard=uds::cards::layout(avenger,432,L"Avenger<br>Lore");
        check(avenger.rate==L"639.5" && avenger.rateInMagazine==L"850"
            && autoCard.top.find(L"WITH RELOAD")!=std::wstring::npos
            && autoCard.top.find(L"IN MAG ")!=std::wstring::npos,"Avenger displays both rates in the same card");
        const auto magOnly=uds::cards::layout(avenger,432,L"Avenger<br>Lore",uds::ShowMagazineRpm);
        const auto reloadOnly=uds::cards::layout(avenger,432,L"Avenger<br>Lore",uds::ShowReloadRpm);
        const auto noRpm=uds::cards::layout(avenger,432,L"Avenger<br>Lore",0);
        check(magOnly.top.find(L">850<")!=std::wstring::npos && magOnly.top.find(L"639.5")==std::wstring::npos
            && reloadOnly.top.find(L">639.5<")!=std::wstring::npos && reloadOnly.top.find(L">850<")==std::wstring::npos
            && noRpm.top.find(L"RPM")==std::wstring::npos,"independent RPM display options");
        uds::cards::applyFireTiming(avenger,{{850,850},{40,40},1,0,1,0,1,1,true,true});
        check(avenger.rate==L"639" && uds::cards::number(337.93f,true)==L"338" && uds::cards::number(17.36f,true)==L"17"
            && uds::cards::range(14.2f,15.9f,true)==L"14–16","round the displayed values after calculation");
        uds::cards::Values typhoon;
        typhoon.peakRate=true; typhoon.mode=L"Spin-up auto"; typhoon.rate=L"1200";
        uds::cards::applyFireTiming(typhoon,{{1200,1200},{360,360},1,0,1,0,1.5f,1.5f,true});
        const auto spinup=uds::cards::layout(typhoon,432,L"Typhoon<br>Lore");
        check(spinup.top.find(L"MAX FIRE RATE")!=std::wstring::npos && spinup.top.find(L">1200<")!=std::wstring::npos
            && spinup.top.find(L"Spin-up auto")!=std::wstring::npos && typhoon.reloadCycle.empty(),
            "Typhoon shows peak RPM and its spin-up mode");
        uds::cards::Values arc;
        arc.fireModeOnly=true; arc.mode=L"Charge shot"; arc.rate=L"1200";
        const auto projector=uds::cards::layout(arc,432,L"Arc Projector<br>Lore");
        check(projector.top.find(L"Charge shot")!=std::wstring::npos
            && projector.top.find(L"1200")==std::wstring::npos,"Arc Projector displays its charge mode without inherited RPM");
        uds::cards::Values semi;
        semi.mode=L"Semi-auto"; semi.rate=L"9000";
        uds::cards::applyFireTiming(semi,{{9000,9000},{5,5},1,.85f,1,1.2f,2.1f,2.1f,true});
        const auto collector=uds::cards::layout(semi,432,L"Heavy Collector Rifle<br>Lore");
        check(semi.rate==L"54.28" && semi.rateInMagazine==L"70.04"
            && collector.top.find(L"Min. interval 0.86 s")!=std::wstring::npos,
            "Heavy Collector Rifle uses its manual refire gate for both rates");
        semi={}; semi.mode=L"Semi-auto"; semi.rate=L"750";
        uds::cards::applyFireTiming(semi,{{750,750},{12,12},1,0,1,0,0,0,false});
        check(semi.rate==L"750" && semi.interval==L"0.08 s","use the nominal interval without a manual refire gate");
        uds::cards::Values burst;
        burst.mode=L"3-round burst"; burst.delay=L"0.4 s";
        uds::cards::applyFireTiming(burst,{{600,600},{3.5f,3.5f},.5f,0,3,.4f,2,2,true});
        check(burst.rate==L"131.25" && burst.rateInMagazine==L"300",
            "count burst gaps and full shots from fractional ammo for both rates");
#else
        uds::LE3AttachmentEffects mattock;
        mattock.add(L"sfxgameeffect_weaponmod_stabilitybonus",-.30f);
        check(std::abs(mattock.scaledValue(3.f,1.f,3.f,mattock.recoil)-2.1f)<.001f &&
            std::abs(mattock.scaledValue(1.5f,1.f,1.05f,mattock.recoil)-1.05f)<.001f,
            "Mattock Stability Damper adjusts hip and aim recoil without double-applying to the equipped actor");
        mattock.add(L"SFXGameEffect_WeaponMod_AccuracyBonus",.15f);
        mattock.add(L"SFXGameEffect_WeaponMod_CrosshairModifier",.15f);
        mattock.add(L"SFXGameEffect_WeaponMod_ZoomShakeModifier",-.60f);
        check(std::abs(mattock.scaledValue(.55f,1.f,.55f,mattock.zoomSpread)-.4675f)<.001f &&
            std::abs(mattock.recoil+.30f)<.001f && !mattock.penetration.bonus,
            "scope changes aimed spread independently of recoil; crosshair and camera shake are separate effects");
        uds::LE3AttachmentEffects secondSlot;
        secondSlot.add(L"SFXGameEffect_WeaponMod_SpareAmmoBonus",.5f);
        secondSlot.add(L"SFXGameEffect_WeaponMod_PenetrationBonus",.8f);
        check(std::trunc(secondSlot.scaledValue(27.5f,1.f,27.5f,secondSlot.reserve))==41.f &&
            std::abs(secondSlot.penetration.bonus-.8f)<.001f && !secondSlot.recoil,
            "reserve capacity and projectile penetration remain independent");
        uds::LE3AttachmentEffects weight;
        weight.add(L"SFXGameEffect_WeaponMod_ExtraWeight",.5f);
        check(weight.hasWeightEffect && weight.weightValue(1.f,1.f)==1.5f,
            "a heavy attachment adds flat weight");
        weight.add(L"SFXGameEffect_WeaponMod_WeightBonus_Shared",-.30f);
        check(std::abs(weight.weightValue(1.f,1.f)-1.05f)<.001f,
            "a DLC lightweight attachment scales after flat weight is added");
        uds::LE3AttachmentEffects removed;
        check(removed.scaledValue(3.f,1.f,2.1f,removed.recoil)==3.f,
            "removing an attachment ignores a stale equipped value");
        removed.markIncomplete();
        check(removed.scaledValue(3.f,1.f,2.1f,removed.recoil)==2.1f,
            "unknown attachment uses the available live value");
        mattock.markIncomplete();
        check(std::abs(mattock.scaledValue(3.f,1.f,3.f,mattock.recoil)-2.1f)<.001f,
            "an unreadable second slot does not suppress the known recoil modifier");
        uds::PenetrationAttachments carnifex;
        carnifex.add(.8f);
        const auto holstered=uds::penetrationDepth(0.f,1.f,1.f,carnifex,std::nullopt);
        check(holstered && !holstered.approximate && std::abs(holstered.meters-.8f)<.001f,
            "Carnifex with a saved rank III piercing attachment and no live weapon");
        uds::PenetrationAttachments attachments;
        attachments.add(.65f);
        attachments.add(std::nullopt);
        attachments.add(0.f);
        const auto depth=uds::penetrationDepth(0.f,1.f,1.f,attachments,std::nullopt);
        check(depth && depth.approximate && std::abs(depth.meters-.65f)<.001f,
            "an unreadable attachment does not hide another attachment's benefit");
        const auto stale=uds::penetrationDepth(0.f,1.f,1.f,attachments,0.f);
        check(stale && stale.approximate && std::abs(stale.meters-.65f)<.001f,
            "an unmodified live weapon does not override the saved attachment");
        const auto live=uds::penetrationDepth(0.f,1.f,1.f,attachments,.9f);
        check(live && !live.approximate && std::abs(live.meters-.9f)<.001f,
            "a live depth can complete the read when it includes the known attachment");
        const auto stock=uds::penetrationDepth(50.f,1.f,1.f,{},.9f);
        check(stock && !stock.approximate && stock.meters==.5f,
            "a complete saved loadout uses innate depth after removing the mod");
        check(!uds::penetrationDepth(0.f,1.f,1.f,{0.f,false},std::nullopt),
            "missing attachments do not fabricate positive penetration");
#endif
        std::cout << "reader, JSON and INI checks passed\n";
    } catch (const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
}

