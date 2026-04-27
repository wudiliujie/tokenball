// Dto.cpp - JSON -> DTO mapping for /api/usage/today.
#include "Dto.h"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace tokenball {

namespace {

// Strict accessor: throws if `key` is absent. Used for required fields so
// missing data fails loud rather than silently defaulting to zero.
const nlohmann::json& require(const nlohmann::json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end()) {
        throw std::runtime_error(std::string("missing field ") + key);
    }
    return *it;
}

TokenCounts parse_counts(const nlohmann::json& j) {
    TokenCounts c;
    c.input          = require(j, "input_tokens").get<std::uint64_t>();
    c.output         = require(j, "output_tokens").get<std::uint64_t>();
    c.cache_read     = require(j, "cache_read_input_tokens").get<std::uint64_t>();
    c.cache_creation = require(j, "cache_creation_input_tokens").get<std::uint64_t>();
    return c;
}

ModelUsage parse_model(const nlohmann::json& j) {
    ModelUsage m;
    m.model    = require(j, "model").get<std::string>();
    m.counts   = parse_counts(require(j, "counts"));
    m.cost_usd = require(j, "cost_usd").get<double>();
    return m;
}

}  // namespace

DailyUsage parse_daily_usage(const std::string& json_text) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json_text);
    } catch (const nlohmann::json::parse_error& e) {
        throw std::runtime_error(std::string("invalid json: ") + e.what());
    }

    DailyUsage d;
    d.date            = require(j, "date").get<std::string>();
    d.total_tokens    = require(j, "total_tokens").get<std::uint64_t>();
    d.total_cost_usd  = require(j, "total_cost_usd").get<double>();

    // by_model is required as an object, but may be empty (no usage today).
    const auto& by_model = require(j, "by_model");
    if (!by_model.is_object()) {
        throw std::runtime_error("field by_model is not an object");
    }
    for (auto it = by_model.begin(); it != by_model.end(); ++it) {
        d.by_model.emplace(it.key(), parse_model(it.value()));
    }

    // updated_at is server bookkeeping; treat as optional.
    if (auto u = j.find("updated_at"); u != j.end() && u->is_string()) {
        d.updated_at = u->get<std::string>();
    }
    return d;
}

}  // namespace tokenball
