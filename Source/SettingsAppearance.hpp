#pragma once
#include <windows.h>
#include <optional>

namespace uds {
class SettingsAppearance {
    HFONT heading{};
public:
    ~SettingsAppearance();
    void attach(HWND dialog);
    static std::optional<INT_PTR> message(HWND dialog,UINT msg,WPARAM wp,LPARAM lp);
};
}
