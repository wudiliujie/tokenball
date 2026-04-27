// app_config_test.cpp - Linux-friendly coverage for app_config_logic.h.
//
// We exercise the JSON shape only (no Win32, no SHGetFolderPathW): the
// AppConfigStore TU just wraps the helpers in tmp+rename file I/O. The
// wstring<->utf8 plumbing in AppConfig.cpp is "to verify on Windows"; here we
// keep the test surface in std::string land which matches the on-disk bytes.
//
// Compile standalone:
//   g++ -std=c++17 -Wall -Wextra -I client/src -I client/third_party
//       client/test/app_config_test.cpp -o app_config_test

#include "app_config_logic.h"

#include <cmath>
#include <cstdio>
#include <string>

using tokenball::AppConfigJson;
using tokenball::serialize_app_config;
using tokenball::deserialize_app_config;

namespace {

int failures = 0;

#define EXPECT(cond) do {                                                    \
    if (!(cond)) {                                                           \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++failures;                                                          \
    }                                                                        \
} while (0)

void test_round_trip_full() {
    AppConfigJson cfg;
    cfg.server_url           = "http://192.0.2.10:8787";
    cfg.refresh_interval_sec = 30;
    cfg.autostart            = true;
    cfg.window_x             = 2400;
    cfg.window_y             = 120;
    cfg.opacity              = 0.85;
    cfg.monitor_positions["\\\\.\\DISPLAY1"] = {100, 50};
    cfg.monitor_positions["\\\\.\\DISPLAY2"] = {-1800, 300};

    std::string text = serialize_app_config(cfg);
    AppConfigJson back = deserialize_app_config(text);

    EXPECT(back.server_url == cfg.server_url);
    EXPECT(back.refresh_interval_sec == cfg.refresh_interval_sec);
    EXPECT(back.autostart == cfg.autostart);
    EXPECT(back.window_x == cfg.window_x);
    EXPECT(back.window_y == cfg.window_y);
    EXPECT(std::fabs(back.opacity - cfg.opacity) < 1e-9);
    EXPECT(back.monitor_positions.size() == 2);
    EXPECT(back.monitor_positions["\\\\.\\DISPLAY1"].first == 100);
    EXPECT(back.monitor_positions["\\\\.\\DISPLAY1"].second == 50);
    EXPECT(back.monitor_positions["\\\\.\\DISPLAY2"].first == -1800);
    EXPECT(back.monitor_positions["\\\\.\\DISPLAY2"].second == 300);
}

void test_empty_object_yields_defaults() {
    AppConfigJson v = deserialize_app_config("{}");
    AppConfigJson def;
    EXPECT(v.server_url == def.server_url);
    EXPECT(v.refresh_interval_sec == def.refresh_interval_sec);
    EXPECT(v.autostart == def.autostart);
    EXPECT(v.window_x == def.window_x);
    EXPECT(v.window_y == def.window_y);
    EXPECT(std::fabs(v.opacity - def.opacity) < 1e-9);
    EXPECT(v.monitor_positions.empty());
}

void test_invalid_json_yields_defaults() {
    AppConfigJson v = deserialize_app_config("{not-json");
    AppConfigJson def;
    EXPECT(v.server_url == def.server_url);
    EXPECT(v.refresh_interval_sec == def.refresh_interval_sec);
    EXPECT(v.monitor_positions.empty());
}

void test_partial_field_recovery() {
    // Mix of valid + wrong-typed fields. Each falls back independently.
    const std::string text = R"({
        "server_url": "http://x",
        "refresh_interval_sec": "not a number",
        "autostart": true,
        "window_x": 99,
        "opacity": 0.5,
        "monitor_positions": {
            "\\\\.\\DISPLAY1": {"x": 10, "y": 20},
            "\\\\.\\DISPLAY9": "not an object"
        }
    })";
    AppConfigJson v = deserialize_app_config(text);
    EXPECT(v.server_url == "http://x");
    EXPECT(v.refresh_interval_sec == 60);     // fell back to default
    EXPECT(v.autostart == true);
    EXPECT(v.window_x == 99);
    EXPECT(std::fabs(v.opacity - 0.5) < 1e-9);
    EXPECT(v.monitor_positions.size() == 1);  // garbage entry skipped
    EXPECT(v.monitor_positions["\\\\.\\DISPLAY1"].first == 10);
}

void test_clamp_opacity_and_interval() {
    const std::string text = R"({
        "refresh_interval_sec": 1,
        "opacity": 5.0
    })";
    AppConfigJson v = deserialize_app_config(text);
    EXPECT(v.refresh_interval_sec == 60);     // 1 < 5 -> reset to 60
    EXPECT(std::fabs(v.opacity - 1.0) < 1e-9);  // clamped to [0,1]
}

void test_monitor_positions_round_trip_many() {
    AppConfigJson cfg;
    for (int i = 1; i <= 4; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "\\\\.\\DISPLAY%d", i);
        cfg.monitor_positions[name] = {i * 100, i * -50};
    }
    std::string text = serialize_app_config(cfg);
    AppConfigJson back = deserialize_app_config(text);
    EXPECT(back.monitor_positions.size() == 4);
    for (int i = 1; i <= 4; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "\\\\.\\DISPLAY%d", i);
        EXPECT(back.monitor_positions[name].first == i * 100);
        EXPECT(back.monitor_positions[name].second == i * -50);
    }
}

void test_serialize_default_roundtrip() {
    AppConfigJson def;
    std::string text = serialize_app_config(def);
    AppConfigJson back = deserialize_app_config(text);
    EXPECT(back.refresh_interval_sec == def.refresh_interval_sec);
    EXPECT(back.window_x == def.window_x);
    EXPECT(back.window_y == def.window_y);
    EXPECT(std::fabs(back.opacity - def.opacity) < 1e-9);
    EXPECT(back.autostart == def.autostart);
    EXPECT(back.server_url == def.server_url);
    EXPECT(back.monitor_positions.empty());
}

}  // namespace

int main() {
    test_round_trip_full();
    test_empty_object_yields_defaults();
    test_invalid_json_yields_defaults();
    test_partial_field_recovery();
    test_clamp_opacity_and_interval();
    test_monitor_positions_round_trip_many();
    test_serialize_default_roundtrip();

    if (failures != 0) {
        std::fprintf(stderr, "%d assertion(s) failed\n", failures);
        return 1;
    }
    std::printf("app_config_test: all assertions passed\n");
    return 0;
}
