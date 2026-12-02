#pragma once

#include "Diagnostics.hpp"
#include <filesystem>

namespace uds {
struct SettingsFileSave {
    bool success{};
    std::optional<Settings> updated;
};

std::optional<std::string> readIni(const std::filesystem::path& path);
SettingsFileSave saveSettingsFile(const std::filesystem::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey);
}
