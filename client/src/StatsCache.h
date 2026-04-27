// StatsCache.h - %APPDATA%\TokenBall\last_stats.json (Stage H).
//
// Persists the most recent successful stats payload so the next launch can
// render real numbers (offline + has_data) instead of "--" before the first
// poll lands. Atomic save shares the same tmp+rename pattern as AppConfig.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

namespace tokenball {

struct CachedStats {
    double   cost_usd      = 0.0;
    uint64_t total_tokens  = 0;
    uint64_t input_tokens  = 0;   // optional; 0 if the cache predates the field
    uint64_t output_tokens = 0;   // optional; 0 if the cache predates the field
    int64_t  saved_at_unix = 0;   // for future "last updated hh:mm" UI hint
};

class StatsCache {
public:
    static std::optional<CachedStats> load();
    static bool save(const CachedStats& s);
    static std::wstring path();
};

}  // namespace tokenball
