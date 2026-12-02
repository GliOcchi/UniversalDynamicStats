#include "ArmorText.hpp"
#include <algorithm>
#include <cwctype>
#include <vector>

namespace uds {
namespace {
using std::wstring_view;
wstring_view trim(wstring_view text) {
    while (!text.empty() && std::iswspace(text.front())) text.remove_prefix(1);
    while (!text.empty() && std::iswspace(text.back())) text.remove_suffix(1);
    return text;
}
bool bonusLine(wstring_view line) {
    if (line.empty() || line.size()>140) return false;
    const auto percent=line.find_last_of(L"%％");
    if (percent==line.npos) return false;
    const auto ending=trim(line.substr(percent+1));
    if (!ending.empty() && ending!=L".") return false;
    auto amount=trim(line.substr(0,percent));
    size_t firstDigit=amount.size();
    while (firstDigit && (iswdigit(amount[firstDigit-1]) || amount[firstDigit-1]==L'.' ||
            amount[firstDigit-1]==L',')) --firstDigit;
    if (firstDigit==amount.size() || !iswdigit(amount.back())) return false;
    const auto prefix=trim(amount.substr(0,firstDigit));
    if (prefix.empty()) return false;
    if ((prefix.ends_with(L'+') || prefix.ends_with(L'-') || prefix.ends_with(L'−'))
        && prefix.find_first_of(L".?!")==prefix.npos) return true;

    std::wstring lower(prefix);
    std::transform(lower.begin(),lower.end(),lower.begin(),[](wchar_t c){ return std::towlower(c); });
    constexpr wstring_view verbs[]={L"increase ",L"increases ",L"reduce ",L"reduces ",L"boost ",
        L"boosts ",L"decrease ",L"decreases "};
    return std::any_of(std::begin(verbs),std::end(verbs),[&](wstring_view verb){ return lower.starts_with(verb); });
}
bool bonusBlock(wstring_view block) {
    while (!block.empty()) {
        const auto end=block.find(L'\n');
        if (!bonusLine(trim(block.substr(0,end)))) return false;
        if (end==block.npos) break;
        block.remove_prefix(end+1);
    }
    return true;
}
}

// Pull standalone bonus lines ahead of the armor description.
ArmorDescription splitArmorDescription(std::wstring_view text) {
    std::wstring normalized;
    normalized.reserve(text.size());
    for (size_t i=0;i<text.size();++i) {
        if (text[i]==L'\r') {
            if (i+1<text.size() && text[i+1]==L'\n') continue;
            normalized+=L'\n';
        } else normalized+=text[i];
    }
    std::vector<wstring_view> blocks;
    auto remaining=trim(normalized);
    while (!remaining.empty()) {
        const auto end=remaining.find(L"\n\n");
        const auto block=trim(remaining.substr(0,end));
        if (!block.empty()) blocks.push_back(block);
        if (end==remaining.npos) break;
        remaining=trim(remaining.substr(end+2));
    }
    if (blocks.size()<2) return {};
    const auto first=blocks.front();
    const bool title=first.size()<=96 && first.find_first_of(L"\n.?!")==first.npos && !bonusBlock(first);
    const size_t firstBody=title ? 1 : 0;
    size_t bonusEnd=blocks.size(), bonusStart=bonusEnd;
    while (bonusStart>firstBody && bonusBlock(blocks[bonusStart-1])) --bonusStart;
    if (bonusStart==bonusEnd) {
        // Also support an already reordered description when revisiting the panel.
        bonusStart=bonusEnd=firstBody;
        while (bonusEnd<blocks.size() && bonusBlock(blocks[bonusEnd])) ++bonusEnd;
    }
    if (bonusStart==bonusEnd || (!title && bonusEnd-bonusStart==blocks.size())) return {};

    ArmorDescription result;
    if (title) result.title=first;
    for (size_t i=firstBody;i<blocks.size();++i) {
        const bool bonus=i>=bonusStart && i<bonusEnd;
        auto& destination=bonus ? result.bonuses : result.lore;
        if (!destination.empty()) destination+=bonus ? L"\n" : L"\n\n";
        destination+=blocks[i];
    }
    return result;
}

std::wstring armorTextHtml(std::wstring_view text) {
    std::wstring html;
    for (size_t i=0;i<text.size();++i) {
        switch (text[i]) {
        case L'&': html+=L"&amp;"; break;
        case L'<': html+=L"&lt;"; break;
        case L'>': html+=L"&gt;"; break;
        case L'\r': if (i+1<text.size() && text[i+1]==L'\n') break; [[fallthrough]];
        case L'\n': html+=L"<br>"; break;
        default: html+=text[i]; break;
        }
    }
    return html;
}
}
