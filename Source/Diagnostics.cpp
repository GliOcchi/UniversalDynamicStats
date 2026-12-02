#include "Diagnostics.hpp"
#ifdef SDK_TARGET_LE2
#include "WeaponStats.hpp"
#endif
#include <charconv>
#include <cmath>
#include <cstdio>

namespace uds {
namespace {
constexpr struct { std::string_view key; unsigned flag; } displayKeys[]={
    {"RoundRPM",RoundRpm},{"RoundDamage",RoundDamage},
    {"ShowRPMWithReload",ShowReloadRpm},{"ShowRPMInMag",ShowMagazineRpm}
#ifdef SDK_TARGET_LE1
    ,{"ShowExtraStats",ShowExtraStats}
#endif
};
std::string_view trim(std::string_view s) {
    auto first = s.find_first_not_of(" \r\t");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \r\t")-first+1);
}
std::string quote(const Name& text) {
    std::string out = "\"";
    for (wchar_t c : text) {
        if (!c) break;
        if (c == L'"' || c == L'\\') out += '\\';
        if (c >= 0x20 && c < 0x7f) out += static_cast<char>(c);
        else {
            char escaped[7];
            std::snprintf(escaped, sizeof escaped, "\\u%04x", static_cast<unsigned>(c));
            out += escaped;
        }
    }
    return out + '"';
}
std::string number(float f) {
    if (!std::isfinite(f)) return "null";
    char buf[48];
    const auto r = std::to_chars(buf, buf+sizeof buf, f);
    return {buf,r.ptr};
}
std::string scaled(const Scaled& s) {
    return "{\"X\":"+number(s.x)+",\"Y\":"+number(s.y)+",\"Value\":"+number(s.value)
        +",\"StaticBonus\":"+number(s.staticBonus)+",\"Level\":"+std::to_string(s.level)
        +",\"MaxLevel\":"+std::to_string(s.maxLevel)+"}";
}
#ifdef SDK_TARGET_LE2
std::string optionalNumber(const std::optional<float>& value) {
    return value ? number(*value) : "null";
}

std::string quantityJson(const WeaponQuantity& quantity) {
    return "{\"configuredX\":"+optionalNumber(quantity.configuredX)
        +",\"configuredY\":"+optionalNumber(quantity.configuredY)
        +",\"base\":"+optionalNumber(quantity.base)
        +",\"resolved\":"+optionalNumber(quantity.resolved)
        +",\"staticMultiplier\":"+optionalNumber(quantity.staticMultiplier)+"}";
}

std::string statsJson(const WeaponStats& stats) {
    return "{\"damage\":"+quantityJson(stats.damage)
        +",\"magazineCapacity\":"+quantityJson(stats.magazineCapacity)
        +",\"reserveCapacity\":"+quantityJson(stats.reserveCapacity)
        +",\"rateOfFireRpm\":"+quantityJson(stats.rateOfFireRpm)
        +",\"nominalFireIntervalSeconds\":"+optionalNumber(stats.nominalFireIntervalSeconds)
        +",\"configuredQuickReloadSeconds\":{\"success\":"+optionalNumber(stats.quickReloadSuccessSeconds)
        +",\"failure\":"+optionalNumber(stats.quickReloadFailureSeconds)+"}"
        +",\"configuredBurstRounds\":"+optionalNumber(stats.configuredBurstRounds)
        +",\"configuredBurstRefireSeconds\":"+optionalNumber(stats.configuredBurstRefireSeconds)+"}";
}
#endif
}

// Read the known INI keys and leave unrelated sections available for round-tripping.
std::optional<Settings> parseSettings(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Settings out;
    std::string_view section;
    bool seenEnabled = false, seenHotkey = false;
#ifndef SDK_TARGET_LE2
    bool seenAutomatic = false;
#endif
    unsigned seenDisplay=0;
    while (!text.empty()) {
        auto pos = text.find('\n');
        auto line = trim(text.substr(0,pos));
        text = pos == text.npos ? std::string_view{} : text.substr(pos+1);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[') {
            if (!line.ends_with(']')) return {};
            section = trim(line.substr(1,line.size()-2));
            continue;
        }
        auto split = line.find('=');
        if (split == line.npos) return {};
        auto key = trim(line.substr(0,split)), value = trim(line.substr(split+1));
        bool enabled = section == "General" && key == "Enabled";
        if (section == "Display") {
            if (key=="SettingsHotkey") {
                if (seenHotkey || value.size()<2 || value.size()>3 ||
                    (value.front()!='F' && value.front()!='f') || value[1]=='0') return {};
                const auto end=value.data()+value.size();
                const auto result=std::from_chars(value.data()+1,end,out.hotkey);
                if (result.ec!=std::errc{} || result.ptr!=end || !validSettingsHotkey(out.hotkey)) return {};
                seenHotkey=true;
            }
            for (const auto& entry : displayKeys) if (key==entry.key) {
                if ((seenDisplay & entry.flag) || (value!="true" && value!="false")) return {};
                seenDisplay|=entry.flag;
                out.display=(out.display & ~entry.flag) | (value=="true" ? entry.flag : 0u);
                break;
            }
        }
        if (enabled) {
            if (seenEnabled || (value!="true" && value!="false")) return {};
            out.enabled=value=="true";
            seenEnabled=true;
        }
#ifndef SDK_TARGET_LE2
        if (section=="Diagnostics" && key=="AutoCapture") {
            if (seenAutomatic || (value!="true" && value!="false")) return {};
            out.automatic=value=="true";
            seenAutomatic=true;
        }
#endif
    }
    if (!seenEnabled) return {};
    return out;
}

// Change only the options edited in this settings session.
std::string updateDisplayIni(std::string_view text,unsigned display,unsigned changed,std::optional<unsigned> hotkey) {
    struct Edit { std::string_view key, value; };
    std::array<Edit,std::size(displayKeys)+1> edits{};
    size_t count=0;
    for (const auto& entry : displayKeys) if (changed & entry.flag)
        edits[count++]={entry.key,display & entry.flag ? "true" : "false"};
    const auto hotkeyValue=hotkey ? "F"+std::to_string(*hotkey) : std::string{};
    if (hotkey) edits[count++]={"SettingsHotkey",hotkeyValue};
    const std::string_view newline=text.find("\r\n")!=text.npos ? "\r\n" : "\n";
    std::string out;
    if (text.starts_with("\xEF\xBB\xBF")) { out.append(text.substr(0,3)); text.remove_prefix(3); }
    bool inDisplay=false;
    size_t displayEnd=std::string::npos;
    while (!text.empty()) {
        const auto end=text.find('\n');
        const auto line=text.substr(0,end==text.npos ? text.size() : end+1);
        text.remove_prefix(line.size());
        const auto body=trim(line.ends_with('\n') ? line.substr(0,line.size()-1) : line);
        if (body.starts_with('[')) {
            if (inDisplay) displayEnd=out.size();
            inDisplay=body.ends_with(']') && trim(body.substr(1,body.size()-2))=="Display";
        }
        auto original=line;
        const auto equals=line.find('=');
        if (inDisplay && equals!=line.npos && !body.starts_with(';') && !body.starts_with('#')) {
            for (auto& edit : edits) {
                if (edit.key.empty() || trim(line.substr(0,equals))!=edit.key) continue;
                const auto firstValue=line.find_first_not_of(" \t",equals+1);
                const auto valueEnd=line.find_first_of(" \t\r\n",firstValue);
                out.append(line.substr(0,firstValue));
                out.append(edit.value);
                original=valueEnd==line.npos ? std::string_view{} : line.substr(valueEnd);
                edit={};
                break;
            }
        }
        out.append(original);
    }
    if (inDisplay) displayEnd=out.size();
    std::string newKeys;
    for (const auto& edit : edits) if (!edit.key.empty())
        newKeys.append(edit.key).append("=").append(edit.value).append(newline);
    if (!newKeys.empty()) {
        if (displayEnd==std::string::npos) {
            displayEnd=out.size();
            newKeys.insert(0,std::string("[Display]").append(newline));
        }
        if (displayEnd>0 && out[displayEnd-1]!='\n') newKeys.insert(0,newline);
        out.insert(displayEnd,newKeys);
    }
    return out;
}

std::string snapshotJson(const Snapshot& s) {
    const char* states[] = {"no-player","no-weapon","unsupported","invalid","equipped"};
    std::string out = "{\"state\":\"" + std::string(states[static_cast<unsigned>(s.state)]) + "\"";
    if (s.state == State::Unsupported || s.state == State::Equipped)
        out += ",\"package\":"+quote(s.package)+",\"class\":"+quote(s.type);
    if (s.state != State::Equipped) return out + "}";
    out += ",\"objectIndex\":"+std::to_string(s.objectIndex)+",\"fields\":{\"Damage\":"+scaled(s.damage)
        +",\"MagSize\":"+scaled(s.magazine)+",\"MaxSpareAmmo\":"+scaled(s.reserve)
        +",\"RateOfFire\":"+scaled(s.rate)+",\"RecoilYawScale\":"+number(s.recoilYaw)
        +",\"AmmoPerShot\":"+number(s.ammoPerShot);
#ifdef SDK_TARGET_LE2
    out += ",\"InitialMagazines\":"+std::to_string(s.initialMagazines)
        +",\"ReloadSuccessDuration\":"+number(s.reloadSuccess)+",\"ReloadFailureDuration\":"+number(s.reloadFailure)
        +",\"BurstRounds\":"+number(s.burstRounds)+",\"BurstRefireTime\":"+number(s.burstRefire);
#else
    out += ",\"ReloadDuration\":"+scaled(s.reload);
#endif
    out += "}";
#ifdef SDK_TARGET_LE2
    if (const auto stats = normalizeWeaponStats(s)) out += ",\"stats\":"+statsJson(*stats);
#endif
    return out+"}";
}
}
