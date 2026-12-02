#pragma once

#include <windows.h>

struct ISharedProxyInterface;

namespace uds {
struct InGameSettingsValues {
    unsigned display;
    unsigned hotkey;
};

void startInGameSettings(ISharedProxyInterface& spi);
#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
void traceInGameSettings(void (*trace)(const char*));
#endif
void requestInGameSettings(HWND window) noexcept;
bool inGameSettingsActive() noexcept;
void pumpInGameSettings(ISharedProxyInterface& spi, InGameSettingsValues current,
    bool (*save)(InGameSettingsValues before, InGameSettingsValues after, void* context), void* context);
bool stopInGameSettings(ISharedProxyInterface& spi);
}
