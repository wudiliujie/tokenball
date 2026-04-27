// app_config_logic.h - Win32-free JSON serialization for AppConfig.
//
// The serialize/deserialize pair lives here (header-only, no Win32) so the
// pure JSON shape can be unit-tested on the Linux dev box. AppConfigStore
// (Win32 file I/O, %APPDATA% path resolution, atomic save) lives in
// AppConfig.{h,cpp} and depends on these helpers under #ifdef _WIN32.
//
// Wire format choice: monitor_positions are keyed by the device name
// (\\.\DISPLAY1, etc.) which only contains ASCII, but on Windows it's stored
// as wstring. To keep the JSON portable we store keys as utf-8 strings; the
// Windows TU does the wstring<->utf8 conversion before/after calling these
// helpers (see AppConfig.cpp). Linux tests therefore exercise the
// "post-conversion" form using std::string keys, which matches the on-disk
// shape exactly.
#pragma once

#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

namespace tokenball {

// Plain-data view of AppConfig used by the JSON helpers. Strings are utf-8.
// On Windows the AppConfig public type uses wstring; the TU converts in/out.
struct AppConfigJson {
    std::string                      server_url;
    int                              refresh_interval_sec = 60;
    bool                             autostart            = false;
    int                              window_x             = 1800;
    int                              window_y             = 60;
    double                           opacity              = 1.0;
    // device_name (utf-8) -> {x, y} offset relative to monitor's rcWork.
    std::map<std::string, std::pair<int, int>> monitor_positions;
};

inline std::string serialize_app_config(const AppConfigJson& cfg) {
    nlohmann::json j;
    j["server_url"]           = cfg.server_url;
    j["refresh_interval_sec"] = cfg.refresh_interval_sec;
    j["autostart"]            = cfg.autostart;
    j["window_x"]             = cfg.window_x;
    j["window_y"]             = cfg.window_y;
    j["opacity"]              = cfg.opacity;
    nlohmann::json mp = nlohmann::json::object();
    for (const auto& kv : cfg.monitor_positions) {
        nlohmann::json point;
        point["x"] = kv.second.first;
        point["y"] = kv.second.second;
        mp[kv.first] = std::move(point);
    }
    j["monitor_positions"] = std::move(mp);
    return j.dump(2);
}

// Best-effort deserializer. Each field independently falls back to the
// AppConfigJson default if missing or wrong-typed. Never throws on shape
// mismatch -- only on outright invalid JSON, which the caller wraps.
inline AppConfigJson deserialize_app_config(const std::string& text) {
    AppConfigJson out;
    if (text.empty()) return out;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const nlohmann::json::parse_error&) {
        return out;
    }
    if (!j.is_object()) return out;

    auto get_string = [&](const char* key, std::string& dst) {
        auto it = j.find(key);
        if (it != j.end() && it->is_string()) dst = it->get<std::string>();
    };
    auto get_int = [&](const char* key, int& dst) {
        auto it = j.find(key);
        if (it != j.end() && it->is_number_integer()) dst = it->get<int>();
        else if (it != j.end() && it->is_number()) dst = static_cast<int>(it->get<double>());
    };
    auto get_bool = [&](const char* key, bool& dst) {
        auto it = j.find(key);
        if (it != j.end() && it->is_boolean()) dst = it->get<bool>();
    };
    auto get_double = [&](const char* key, double& dst) {
        auto it = j.find(key);
        if (it != j.end() && it->is_number()) dst = it->get<double>();
    };

    get_string("server_url",           out.server_url);
    get_int   ("refresh_interval_sec", out.refresh_interval_sec);
    get_bool  ("autostart",            out.autostart);
    get_int   ("window_x",             out.window_x);
    get_int   ("window_y",             out.window_y);
    get_double("opacity",              out.opacity);

    auto mp_it = j.find("monitor_positions");
    if (mp_it != j.end() && mp_it->is_object()) {
        for (auto kv = mp_it->begin(); kv != mp_it->end(); ++kv) {
            if (!kv.value().is_object()) continue;
            int x = 0, y = 0;
            auto xit = kv.value().find("x");
            auto yit = kv.value().find("y");
            if (xit != kv.value().end() && xit->is_number()) x = xit->get<int>();
            if (yit != kv.value().end() && yit->is_number()) y = yit->get<int>();
            out.monitor_positions[kv.key()] = {x, y};
        }
    }

    // Clamp opacity to a sane range so a corrupt file can't render the ball
    // permanently invisible.
    if (out.opacity < 0.0) out.opacity = 0.0;
    if (out.opacity > 1.0) out.opacity = 1.0;
    // Refresh interval guard rails mirror the CLI parser in gui_main.cpp.
    if (out.refresh_interval_sec < 5 || out.refresh_interval_sec > 86400) {
        out.refresh_interval_sec = 60;
    }
    return out;
}

}  // namespace tokenball
