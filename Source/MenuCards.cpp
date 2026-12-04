#include "UdsRussian.hpp"
#include "MenuCards.hpp"
#include <algorithm>
#include <cmath>
#include <cwctype>

namespace uds::cards {
using std::wstring;
wstring number(float value,bool round) {
    if (!std::isfinite(value) || value < 0 || value >= 1e7f) return L"";
    if (round) return std::to_wstring(std::lround(value));
    const long n = std::lround(static_cast<double>(value) * 100);
    wstring s = std::to_wstring(n / 100);
    if (n % 100) {
        s += L'.';
        s += wchar_t(L'0' + n / 10 % 10);
        if (n % 10) s += wchar_t(L'0' + n % 10);
    }
    return s;
}
wstring range(float a,float b,bool round) {
    auto x = number(a,round), y = number(b,round);
    if (x.empty() || y.empty()) return L"";
    return x == y ? x : x + L"–" + y;
}
wstring fireMode(float rounds, float delay, bool automatic) {
    const bool timedRefire = delay > 0 && std::isfinite(delay);
    if (rounds > 1 && std::floor(rounds) == rounds && !number(rounds).empty()
        && (timedRefire || !automatic))
        return number(rounds) + L"-round burst";
    // These one-shot presets use a long hold-to-refire delay and reset on release.
    if (!automatic || (rounds == 1 && timedRefire && delay >= 999.f)) return L"Semi-auto";
    return L"Auto";
}
void applyFireTiming(Values& v, const FireTiming& t) {
    const auto positive = [](float value) { return value>0 && std::isfinite(value); };
    std::array<double,2> shots{};
    if (positive(t.ammoPerShot)) {
        for (size_t i=0;i<shots.size();++i)
            if (positive(t.capacity[i])) shots[i]=std::floor(double(t.capacity[i])/t.ammoPerShot);
    }
    const bool semi = v.mode==L"Semi-auto";
    const bool single = (semi || v.mode==L"Auto") && shots[0]==1 && shots[1]==1;
    if (single) {
        v.mode=L"Single shot";
        v.fireModeOnly=true;
    } else if (v.fireModeOnly || v.peakRate || v.mode==L"Continuous beam") {
        return;
    }

    float reload=t.standardReload;
    if (positive(t.quickReload) && (!positive(reload) || t.quickReload<reload)) reload=t.quickReload;
    const bool includeReload=t.reloadable && positive(reload) && shots[0]>=1 && shots[1]>=1;
    const bool hasGate=semi && positive(t.minRefire) && t.burstRounds>=0 && std::isfinite(t.burstRounds);
    const bool hasBurst=t.burstRounds>1 && std::floor(t.burstRounds)==t.burstRounds && !v.delay.empty();
    std::array<float,2> intervals{}, cycleRates{}, magazineRates{};
    for (size_t i=0;i<intervals.size();++i) {
        if (single) {
            if (includeReload) cycleRates[i]=60.f/reload;
            continue;
        }
        if (!positive(t.rpm[i])) {
            if (semi) v.interval=L"—";
            return;
        }
        const float nominal=60.f/t.rpm[i];
        // StartBurstFire adds the nominal burst duration to the manual refire gate.
        intervals[i]=hasGate ? std::max(nominal,t.minRefire+t.burstRounds*nominal) : nominal;
        if (includeReload) {
            const double spaces=shots[i]-1;
            const double pauses=hasBurst ? std::floor(spaces/t.burstRounds) : 0;
            const double burstGap=hasBurst ? std::max(0.f,t.burstDelay-nominal) : 0;
            const double firingSeconds=spaces*intervals[i]+pauses*burstGap;
            cycleRates[i]=float(60.0*shots[i]/(firingSeconds+reload));
            if (spaces>0 && firingSeconds>0) magazineRates[i]=float(60.0*spaces/firingSeconds);
        }
    }
    if (semi && !single) {
        const auto seconds=range(std::min(intervals[0],intervals[1]),std::max(intervals[0],intervals[1]));
        v.interval=seconds.empty() ? L"—" : seconds+L" "+uds_loc::text(L"s");
        if (hasGate) v.rate=range(60.f/std::max(intervals[0],intervals[1]),
            60.f/std::min(intervals[0],intervals[1]),t.roundRpm);
    }
    if (includeReload && positive(cycleRates[0]) && positive(cycleRates[1])) {
        const auto rpm=range(std::min(cycleRates[0],cycleRates[1]),std::max(cycleRates[0],cycleRates[1]),t.roundRpm);
        if (!rpm.empty()) {
            v.rate=rpm;
            v.reloadCycle=number(reload)+L" "+uds_loc::text(L"s");
            v.fireModeOnly=false;
            if (positive(magazineRates[0]) && positive(magazineRates[1]))
                v.rateInMagazine=range(std::min(magazineRates[0],magazineRates[1]),
                    std::max(magazineRates[0],magazineRates[1]),t.roundRpm);
        }
    }
}
void plasmaDamage(Values& v, float low, float high, std::optional<float> current,
        const std::array<float,3>& hitScales, std::optional<float> unchargedScale,bool round) {
    for (float scale : hitScales) if (number(scale).empty()) return;
    const float totalScale = hitScales[0]+hitScales[1]+hitScales[2];
    const auto charged = range(low*totalScale,high*totalScale);
    if (charged.empty()) return;

    v.charged = true;
    v.damage = range(low*totalScale,high*totalScale,round);
    if (current) {
        const float value=*current*totalScale;
        v.current = number(value)==charged ? L"" : number(value,round);
    }
    if (unchargedScale && !number(*unchargedScale).empty()) {
        const float scale = totalScale * *unchargedScale;
        v.uncharged = range(low*scale,high*scale,round);
        if (current) {
            const float value=*current*scale;
            v.unchargedCurrent = number(value)==range(low*scale,high*scale) ? L"" : number(value,round);
        }
    }
}
namespace {
wstring font(wstring s, int size, const wchar_t* color, bool bold = false) {
    if (s.empty()) s = L"—";
    if (bold) s = L"<b>" + s + L"</b>";
    return L"<font size='" + std::to_wstring(size) + L"' color='" + color + L"'>" + s + L"</font>";
}
wstring row(std::initializer_list<int> stops, std::initializer_list<wstring> cells) {
    wstring s = L"<textformat leftmargin='6' tabstops='[";
    for (int stop : stops) {
        if (s.back() != L'[') s += L',';
        s += std::to_wstring(stop);
    }
    s += L"]'>";
    bool first = true;
    for (const auto& cell : cells) {
        if (!first) s += L"<tab>";
        s += cell;
        first = false;
    }
    return s + L"<br></textformat>";
}
wstring gap(int size) { return font(L"&nbsp;<br>",size,L"#F5E2CA"); }
wstring localMode(const wstring& mode) {
    constexpr std::wstring_view burst = L"-round burst";
    if (mode.ends_with(burst))
        return asi_locale::with(uds_loc::text(L"{rounds}-round burst"), L"{rounds}", mode.substr(0, mode.size() - burst.size()));
    return uds_loc::text(mode.c_str());
}
wstring label(wstring s) { return font(s,11,L"#E6B98A",true); }
wstring val(wstring s, int size = 15) { return font(s,size,L"#FFF1DE",true); }
wstring angle(const wstring& s) { return s.empty() ? L"—" : s + L"°"; }
}
Layout layout(const Values& v,float width,const wstring& original,unsigned display) {
    Layout l{};
    l.width = width;
    const int col = int(width / 3);
    l.column = float(col);
    const int defenseLeft = int(width*.18f);
    const int defenseColumn = (int(width)-defenseLeft)/3;
    l.protectionLeft = float(defenseLeft);
    l.protectionColumn = float(defenseColumn);
    // Preserve the localized title and lore provided by the selected list entry.
    // An older installed merge put its own formatter between those two parts.
    wstring source = original;
    auto prior = source.find(L"<textformat tabstops='[178]'><font color='#FFAC92'><b>DAMAGE");
    if (prior != wstring::npos) {
        const auto end = source.find(L"</textformat>", prior);
        if (end != wstring::npos) source.erase(prior, end + 13 - prior);
    }
    auto folded = source;
    std::transform(folded.begin(),folded.end(),folded.begin(),[](wchar_t c){return wchar_t(std::towlower(c));});
    auto br = folded.find(L"<br");
    auto nl = source.find_first_of(L"\r\n");
    auto cut = std::min(br,nl);
    if (cut != wstring::npos) {
        l.title = source.substr(0,cut) + L"<br>";
        size_t cursor = cut;
        while (cursor < source.size()) {
            if (iswspace(source[cursor])) { ++cursor; continue; }
            if (folded.compare(cursor,3,L"<br") != 0) break;
            auto end = folded.find(L'>',cursor+3);
            if (end == wstring::npos) break;
            cursor = end+1;
        }
        l.lore = source.substr(cursor);
    } else {
        l.lore = source;
    }
    const auto hits = v.pellets ? L" ×" + std::to_wstring(*v.pellets) : L"";
    const auto damageLabel = label(v.charged ? uds_loc::text(L"CHARGED DAMAGE") : uds_loc::text(L"BASE DAMAGE"));
    const bool reloadRate = !v.reloadCycle.empty() && (display & ShowReloadRpm);
    const bool inMagazine = !v.rateInMagazine.empty() && (display & ShowMagazineRpm);
    const bool modeOnly = v.fireModeOnly || (!reloadRate && !inMagazine
        && (!v.reloadCycle.empty() || !(display & ShowMagazineRpm)));
    const auto& rate = !reloadRate && inMagazine ? v.rateInMagazine : v.rate;
    const auto fireLabel = label(modeOnly ? uds_loc::text(L"FIRE MODE") : reloadRate ? uds_loc::text(L"WITH RELOAD") :
        inMagazine ? uds_loc::text(L"IN MAG") : v.peakRate ? uds_loc::text(L"MAX FIRE RATE") : uds_loc::text(L"FIRE RATE"));
    const int n = rate.size() > 5 || v.damage.size() > 6 || col<110 ? 18 : 25;
    const bool showModeBelow = !modeOnly && (reloadRate || inMagazine || v.peakRate || col<132 || v.mode.size()>12);
    if (!modeOnly && !showModeBelow) {
        l.top = row({col,col+63,2*col},{damageLabel,fireLabel,
            font(localMode(v.mode),9,L"#FFAA63",true),label(uds_loc::text(L"MAG / RESERVES"))});
    } else {
        l.top = row({col,2*col},{damageLabel,fireLabel,label(uds_loc::text(L"MAG / RESERVES"))});
    }
    const auto damageSuffix = hits.empty() ? L"" : font(hits,12,L"#E6B98A",true);
    const auto fireValue = modeOnly ? font(localMode(v.mode),14,L"#FFAA63",true) :
        val(rate,n)+font((std::wstring(L" ") + uds_loc::text(L"RPM")),10,L"#E6B98A");
    l.top = gap(3) + l.top + row({col,2*col},{font(v.damage,n,L"#FFA052",true)+damageSuffix,
            fireValue,
            val(v.magazine,n) + font(L" / " + (v.reserve.empty()? L"—" : v.reserve),13,L"#E6B98A")});
    const auto current = v.current.empty() ? font(L"&nbsp;",10,L"#BFEBD7") :
        font(asi_locale::with(uds_loc::text(L"Current {damage}"), L"{damage}", v.current) + hits,11,L"#BFEBD7",true);
    const auto mode = showModeBelow ? font(localMode(v.mode),10,L"#FFAA63",true) : font(L"&nbsp;",10,L"#E6B98A");
    l.top += row({col},{current,mode});
    if (reloadRate && inMagazine) {
        const auto secondary = font(std::wstring(uds_loc::text(L"IN MAG")) + L" ",9,L"#E6B98A",true)
            + val(v.rateInMagazine,11) + font((std::wstring(L" ") + uds_loc::text(L"RPM")),9,L"#E6B98A");
        l.top += row({col},{L"&nbsp;",secondary});
    }
    if (!v.uncharged.empty() && col>=112) {
        l.top += row({col},{font(asi_locale::with(uds_loc::text(L"Uncharged {damage}"), L"{damage}", v.uncharged),10,L"#E6B98A",true)});
        if (!v.unchargedCurrent.empty())
            l.top += row({col},{font(asi_locale::with(uds_loc::text(L"Current {damage}"), L"{damage}", v.unchargedCurrent),10,L"#BFEBD7",true)});
    }
    if (reloadRate && v.mode==L"Single shot") {
        l.top += row({col},{L"&nbsp;",font(asi_locale::with(uds_loc::text(L"Reload cycle {time}"), L"{time}", v.reloadCycle),9,L"#E6B98A")});
    } else if (!v.interval.empty()) {
        l.top += row({col},{L"&nbsp;",font(asi_locale::with(uds_loc::text(L"Min. interval {time}"), L"{time}", v.interval),9,L"#E6B98A")});
    } else if (!v.delay.empty()) {
        l.top += row({col},{L"&nbsp;",font(asi_locale::with(uds_loc::text(L"Burst delay {time}"), L"{time}", v.delay),9,L"#E6B98A")});
    }
    const wchar_t* colors[] = {L"#FFD267",L"#82D5FF",L"#D3A4F0"};
    const int shield = defenseLeft+defenseColumn, barrier = shield+defenseColumn;
    const int barGap = int(defenseColumn*.55f);
    l.protection = gap(4) + row({defenseLeft,shield,barrier},{font(uds_loc::text(L"DAMAGE VS."),10,L"#E6B98A",true),
        font(uds_loc::text(L"ARMOR"),10,colors[0],true),font(uds_loc::text(L"SHIELDS"),10,colors[1],true),font(uds_loc::text(L"BARRIERS"),10,colors[2],true)})
        + row({defenseLeft+barGap,shield+barGap,barrier+barGap},{L"&nbsp;",
            val(uds_loc::text(v.defenses[0].c_str()),11),val(uds_loc::text(v.defenses[1].c_str()),11),
            val(uds_loc::text(v.defenses[2].c_str()),11)});
    const int hip = int(width/3), aim = int(2*width/3);
    l.handling = gap(4) + row({hip,aim},{font(uds_loc::text(L"ACCURACY"),11,L"#FFA052",true),label(uds_loc::text(L"HIP")),label(uds_loc::text(L"AIM"))});
    l.handling += row({hip,aim},{label(uds_loc::text(L"SPREAD")),val(angle(v.hipSpread),13),val(angle(v.aimSpread),13)});
    l.handling += row({hip,aim},{label(uds_loc::text(L"RECOIL")),val(angle(v.hipRecoil),13),val(angle(v.aimRecoil),13)});
    return l;
}
}
