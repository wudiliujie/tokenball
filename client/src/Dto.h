// Dto.h - Data transfer objects mirroring the server's snake_case JSON.
#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace tokenball {

struct TokenCounts {
    std::uint64_t input = 0;
    std::uint64_t output = 0;
    std::uint64_t cache_read = 0;
    std::uint64_t cache_creation = 0;
};

struct ModelUsage {
    std::string model;
    TokenCounts counts;
    double cost_usd = 0.0;
};

struct DailyUsage {
    std::string date;
    std::uint64_t total_tokens = 0;
    double total_cost_usd = 0.0;
    std::map<std::string, ModelUsage> by_model;
    std::string updated_at;
};

// Throws std::runtime_error on parse failure or missing required fields.
DailyUsage parse_daily_usage(const std::string& json_text);

}  // namespace tokenball
