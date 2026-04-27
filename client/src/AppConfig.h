// AppConfig.h - %APPDATA%\TokenBall\config.json read/write (Stage H).
//
// Design notes:
//   - Path: SHGetFolderPathW(CSIDL_APPDATA) + L"\\TokenBall\\". Directory is
//     created via SHCreateDirectoryExW on first save/load.
//   - Atomic save: write to config.json.tmp in the same directory then
//     MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH). This
//     guarantees a half-written file from a crash never replaces the good one.
//   - JSON shape: see app_config_logic.h. wstring fields are utf-8 encoded
//     before serialize and decoded after deserialize.
//   - Failure policy: load() returns a default-constructed AppConfig on any
//     read/parse error; save() returns false but does not surface to UI
//     (gui_main only OutputDebugStrings).
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <map>
#include <string>

namespace tokenball {

struct AppConfig {
    std::wstring server_url;
    int          refresh_interval_sec = 60;
    bool         autostart            = false;
    int          window_x             = 1800;
    int          window_y             = 60;
    double       opacity              = 1.0;
    // device_name (e.g. "\\\\.\\DISPLAY1") -> POINT (offset relative to rcWork).
    std::map<std::wstring, POINT> monitor_positions;
};

class AppConfigStore {
public:
    // Returns a default-constructed AppConfig if the file is missing or
    // unparseable. *is_first_run is set to true iff the file did not exist.
    static AppConfig load(bool* is_first_run = nullptr);

    // Atomic write: tmp file + MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH).
    // Returns false on any I/O or directory-creation failure.
    static bool save(const AppConfig& cfg);

    // %APPDATA%\TokenBall\config.json. Creates the directory if missing.
    static std::wstring config_path();

    // %APPDATA%\TokenBall\. Creates the directory if missing.
    static std::wstring data_dir();
};

}  // namespace tokenball
