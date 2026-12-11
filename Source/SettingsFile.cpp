#include "SettingsFile.hpp"
#include <windows.h>
#include <fstream>

namespace uds {
namespace fs=std::filesystem;
namespace {
constexpr std::size_t maxSettingsBytes = 8192;
}

std::optional<std::string> readIni(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);
    if (!file) return {};
    // Leave room to detect a file beyond the F11 settings size limit.
    char buffer[maxSettingsBytes + 1];
    file.read(buffer,sizeof buffer);
    if (!file.eof() || file.bad()) return {};
    return std::string(buffer,static_cast<size_t>(file.gcount()));
}
SettingsFileSave saveSettingsFile(const fs::path& path, unsigned initial, unsigned draft,
    unsigned initialHotkey, unsigned hotkey) {
    if (!validSettingsHotkey(hotkey)) return {};
    // Carry only the options the player changed in F11 over to the disk copy.
    const unsigned changed=draft^initial;
    const bool changedHotkey=hotkey!=initialHotkey;
    if (!changed && !changedHotkey) return {true,{}};

    std::error_code error;
    const bool exists=fs::exists(path,error);
    if (error) return {};
    const auto before=exists ? readIni(path) : std::optional<std::string>(
        "[General]\nEnabled=true\n");
    if (!before) return {};
    auto settings=parseSettings(*before);
    if (!settings) return {};
    settings->display=(settings->display & ~changed) | (draft & changed);
    if (changedHotkey) settings->hotkey=hotkey;
    const auto updated=updateDisplayIni(*before,settings->display,changed,
        changedHotkey ? std::optional<unsigned>{hotkey} : std::nullopt);
    if (updated.size()>maxSettingsBytes || !parseSettings(updated)) return {};

    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(path.parent_path().c_str(),L"uds",0,temporary)) return {};
    std::ofstream file(fs::path(temporary),std::ios::binary|std::ios::trunc);
    file.write(updated.data(),static_cast<std::streamsize>(updated.size()));
    file.close();
    // A manual INI edit during this save takes precedence over our snapshot.
    const bool unchanged=exists ? readIni(path)==before : !fs::exists(path,error) && !error;
    const DWORD moveFlags=MOVEFILE_WRITE_THROUGH | (exists ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!file || !unchanged || !MoveFileExW(temporary,path.c_str(),moveFlags)) {
        DeleteFileW(temporary);
        return {};
    }
    return {true,settings};
}

}
