#pragma once

#include <windows.h>
#include <atomic>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>

namespace asi_locale {

enum class Mode { Auto, English, Russian };

// All providers use the same settings file next to the game's ordinary ASIs.
inline std::wstring settingsPath() {
    wchar_t path[32768]{};
    const auto size = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!size || size >= ARRAYSIZE(path)) return {};
    auto* slash = std::wcsrchr(path, L'\\');
    if (!slash) return {};
    return std::wstring(path, slash + 1) + L"ASI\\AssortedAsiMenu.ini";
}

inline bool isRussian(std::wstring_view code) noexcept {
    return code == L"ru" || code == L"rus" || code == L"ru-ru" || code == L"ru_ru";
}

inline std::wstring fold(std::wstring word) {
    for (auto& ch : word) ch = static_cast<wchar_t>(std::towlower(ch));
    return word;
}

inline Mode readMode(const wchar_t* path) {
    wchar_t configured[32]{};
    if (*path) GetPrivateProfileStringW(L"Menu", L"Language", L"", configured, ARRAYSIZE(configured), path);
    const auto value = fold(configured);
    if (isRussian(value)) return Mode::Russian;
    return !value.empty() && value != L"auto" ? Mode::English : Mode::Auto;
}

inline std::atomic<Mode>& selectedMode() {
    static std::atomic<Mode> value{readMode(settingsPath().c_str())};
    return value;
}

inline Mode mode() { return selectedMode().load(std::memory_order_relaxed); }

inline void refreshMode() {
    selectedMode().store(readMode(settingsPath().c_str()), std::memory_order_relaxed);
}

inline bool saveMode(const wchar_t* path, Mode value) {
    const auto* code = value == Mode::Russian ? L"RUS" : value == Mode::English ? L"EN" : L"Auto";
    if (!*path || !WritePrivateProfileStringW(L"Menu", L"Language", code, path)) return false;
    selectedMode().store(value, std::memory_order_relaxed);
    return true;
}

inline bool russian() {
    const auto current = mode();
    if (current != Mode::Auto) return current == Mode::Russian;
    static const bool detected = [] {
        // Unreal's explicit language flag takes precedence over the OS language.
        const auto command = fold(GetCommandLineW());
        constexpr std::wstring_view flags[]{L"-language=", L"-culture=", L"-locale="};
        for (const auto flag : flags) {
            auto begin = command.find(flag);
            while (begin != std::wstring::npos && begin != 0
                && command[begin - 1] != L' ' && command[begin - 1] != L'\t'
                && command[begin - 1] != L'"') {
                begin = command.find(flag, begin + flag.size());
            }
            if (begin == std::wstring::npos) continue;
            begin += flag.size();
            if (begin < command.size() && command[begin] == L'"') ++begin;
            const auto end = command.find_first_of(L" \t\"", begin);
            return isRussian(std::wstring_view(command).substr(begin, end - begin));
        }
        return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
    }();
    return detected;
}

struct Translation { std::wstring_view source; const wchar_t* russian; };

template<std::size_t Size>
const wchar_t* translate(const Translation (&strings)[Size], const wchar_t* english) {
    if (!russian()) return english;
    for (const auto& entry : strings) {
        if (entry.source == english) return entry.russian;
    }
    return english;
}

inline std::wstring with(std::wstring_view pattern, std::wstring_view token, std::wstring_view value) {
    std::wstring text(pattern);
    if (const auto pos = text.find(token); pos != std::wstring::npos) text.replace(pos, token.size(), value);
    return text;
}

} // namespace asi_locale
