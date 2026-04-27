// BallLogic.h - Pure logic for the floating ball: color level + number formatting.
// Header-only and free of Win32 deps so the same functions back the Linux unit
// test (level_test.cpp) and the Windows BallWindow.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace tokenball {

enum class BallLevel { Green, Yellow, Red, Offline };

// Decide what color tier to draw. Offline always wins; otherwise threshold by cost.
// has_data=false means "we never got a successful poll yet" -> render as Offline
// (gray + red ring + "--" text), matching the design doc 5.8.
inline BallLevel compute_ball_level(double cost_usd, bool offline, bool has_data) {
    if (offline || !has_data) return BallLevel::Offline;
    if (cost_usd < 5.0)  return BallLevel::Green;
    if (cost_usd < 20.0) return BallLevel::Yellow;
    return BallLevel::Red;
}

// 1234567 -> "1,234,567". Pure ASCII; avoids std::locale entirely so the result
// is identical on Windows + Linux test runs.
inline std::string format_thousands(uint64_t v) {
    std::string raw = std::to_string(v);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3);
    int n = static_cast<int>(raw.size());
    for (int i = 0; i < n; ++i) {
        if (i != 0 && (n - i) % 3 == 0) out.push_back(',');
        out.push_back(raw[i]);
    }
    return out;
}

inline std::wstring format_thousands_w(uint64_t v) {
    std::string s = format_thousands(v);
    return std::wstring(s.begin(), s.end());
}

// Compact SI-style short form for tight real-estate (secondary ball labels).
// <1k keeps the raw integer; K / M / B suffix otherwise with adaptive precision
// so the width stays within ~5 glyphs. Plain ASCII, locale-free.
inline std::string format_compact(uint64_t v) {
    auto fmt = [](double val, char suffix) {
        char buf[32];
        if (val < 10.0) {
            std::snprintf(buf, sizeof(buf), "%.2f%c", val, suffix);
        } else if (val < 100.0) {
            std::snprintf(buf, sizeof(buf), "%.1f%c", val, suffix);
        } else {
            std::snprintf(buf, sizeof(buf), "%.0f%c", val, suffix);
        }
        return std::string(buf);
    };
    if (v < 1000ULL)          return std::to_string(v);
    if (v < 1000000ULL)       return fmt(v / 1000.0,       'K');
    if (v < 1000000000ULL)    return fmt(v / 1000000.0,    'M');
    return fmt(v / 1000000000.0, 'B');
}

inline std::wstring format_compact_w(uint64_t v) {
    std::string s = format_compact(v);
    return std::wstring(s.begin(), s.end());
}

}  // namespace tokenball
