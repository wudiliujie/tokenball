// AppConfig.cpp - %APPDATA% config.json reader/writer.

#include "AppConfig.h"
#include "app_config_logic.h"

#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")

namespace tokenball {

namespace {

std::wstring widen_utf8(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        &out[0], n);
    return out;
}

std::string narrow_utf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(),
                                static_cast<int>(s.size()),
                                nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        &out[0], n, nullptr, nullptr);
    return out;
}

// Resolve %APPDATA%\TokenBall\, creating it if needed. Empty on failure.
std::wstring resolve_data_dir() {
    wchar_t appdata[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr,
                                SHGFP_TYPE_CURRENT, appdata))) {
        return std::wstring();
    }
    std::wstring dir = appdata;
    if (!dir.empty() && dir.back() != L'\\') dir.push_back(L'\\');
    dir += L"TokenBall\\";

    // SHCreateDirectoryExW returns ERROR_ALREADY_EXISTS if the dir exists,
    // which we treat as success. ERROR_FILE_EXISTS is the same idea on some
    // SDK versions.
    int rc = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (rc != ERROR_SUCCESS && rc != ERROR_ALREADY_EXISTS &&
        rc != ERROR_FILE_EXISTS) {
        return std::wstring();
    }
    return dir;
}

bool read_whole_file(const std::wstring& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return false;
    std::ostringstream oss;
    oss << f.rdbuf();
    out = oss.str();
    return true;
}

AppConfigJson to_json_view(const AppConfig& cfg) {
    AppConfigJson v;
    v.server_url           = narrow_utf8(cfg.server_url);
    v.refresh_interval_sec = cfg.refresh_interval_sec;
    v.autostart            = cfg.autostart;
    v.window_x             = cfg.window_x;
    v.window_y             = cfg.window_y;
    v.opacity              = cfg.opacity;
    for (const auto& kv : cfg.monitor_positions) {
        v.monitor_positions[narrow_utf8(kv.first)] =
            {static_cast<int>(kv.second.x), static_cast<int>(kv.second.y)};
    }
    return v;
}

AppConfig from_json_view(const AppConfigJson& v) {
    AppConfig cfg;
    cfg.server_url           = widen_utf8(v.server_url);
    cfg.refresh_interval_sec = v.refresh_interval_sec;
    cfg.autostart            = v.autostart;
    cfg.window_x             = v.window_x;
    cfg.window_y             = v.window_y;
    cfg.opacity              = v.opacity;
    for (const auto& kv : v.monitor_positions) {
        POINT p;
        p.x = kv.second.first;
        p.y = kv.second.second;
        cfg.monitor_positions[widen_utf8(kv.first)] = p;
    }
    return cfg;
}

}  // namespace

std::wstring AppConfigStore::data_dir() {
    return resolve_data_dir();
}

std::wstring AppConfigStore::config_path() {
    std::wstring dir = resolve_data_dir();
    if (dir.empty()) return std::wstring();
    return dir + L"config.json";
}

AppConfig AppConfigStore::load(bool* is_first_run) {
    AppConfig def;
    std::wstring path = config_path();
    if (path.empty()) {
        if (is_first_run) *is_first_run = true;
        return def;
    }
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        if (is_first_run) *is_first_run = true;
        return def;
    }
    if (is_first_run) *is_first_run = false;

    std::string text;
    if (!read_whole_file(path, text)) return def;
    try {
        AppConfigJson v = deserialize_app_config(text);
        return from_json_view(v);
    } catch (...) {
        return def;
    }
}

bool AppConfigStore::save(const AppConfig& cfg) {
    std::wstring dir = resolve_data_dir();
    if (dir.empty()) return false;
    std::wstring final_path = dir + L"config.json";
    std::wstring tmp_path   = dir + L"config.json.tmp";

    std::string body;
    try {
        body = serialize_app_config(to_json_view(cfg));
    } catch (...) {
        return false;
    }

    {
        std::ofstream f(tmp_path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(body.data(), static_cast<std::streamsize>(body.size()));
        if (!f.good()) return false;
    }
    if (!MoveFileExW(tmp_path.c_str(), final_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        // Best-effort cleanup so the .tmp doesn't linger.
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    return true;
}

}  // namespace tokenball
