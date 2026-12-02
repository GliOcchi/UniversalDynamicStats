#pragma once

#include <cstdint>

// Versioned Win64 C ABI. The host copies text and does not retain callbacks across calls.
namespace asi_menu {
inline constexpr unsigned maxToggles = 8;
inline constexpr unsigned labelSize = 80;
inline constexpr unsigned descriptionSize = 160;
inline constexpr uint32_t providerDescription = maxToggles;
inline constexpr unsigned captionLimit = 511;

struct ProviderV1 {
    uint32_t size;
    uint32_t count;
    uint32_t values;
    uint32_t priority;
    uint32_t hotkey;
    wchar_t id[48];
    wchar_t title[labelSize];
    wchar_t labels[maxToggles][labelSize];
};

using DescribeProviderV1 = int (*)(ProviderV1*);
using DescribeOptionV1 = const wchar_t* (*)(uint32_t index);
using SaveProviderV1 = int (*)(uint32_t changedMask, uint32_t values, uint32_t hotkey);
using PublishCaptionV2 = int (*)(const wchar_t* text, uint32_t length, uint32_t milliseconds);

inline constexpr char describeExport[] = "AssortedAsiMenuDescribeV1";
inline constexpr char describeOptionExport[] = "AssortedAsiMenuDescribeOptionV1";
inline constexpr char saveExport[] = "AssortedAsiMenuSaveV1";
inline constexpr char captionExport[] = "AssortedAsiMenuCaptionV2";
}
