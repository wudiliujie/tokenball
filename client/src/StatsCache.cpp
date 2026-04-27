// StatsCache.cpp - last_stats.json reader/writer.

#include "StatsCache.h"
#include "AppConfig.h"  // for AppConfigStore::data_dir()

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

namespace tokenball {

namespace {

constexpr wchar_t kFileName[] = L"last_stats.json";

bool read_whole_file(const std::wstring& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return false;
    std::ostringstream oss;
    oss << f.rdbuf();
    out = oss.str();
    return true;
}

}  // namespace

std::wstring StatsCache::path() {
    std::wstring dir = AppConfigStore::data_dir();
    if (dir.empty()) return std::wstring();
    return dir + kFileName;
}

std::optional<CachedStats> StatsCache::load() {
    std::wstring p = path();
    if (p.empty()) return std::nullopt;
    DWORD attrs = GetFileAttributesW(p.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return std::nullopt;

    std::string text;
    if (!read_whole_file(p, text)) return std::nullopt;

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (...) {
        return std::nullopt;
    }
    if (!j.is_object()) return std::nullopt;

    auto read_u64 = [](const nlohmann::json& j, const char* key, uint64_t& dst) {
        auto it = j.find(key);
        if (it == j.end()) return;
        if (it->is_number_unsigned()) {
            dst = it->get<uint64_t>();
        } else if (it->is_number()) {
            double d = it->get<double>();
            if (d >= 0) dst = static_cast<uint64_t>(d);
        }
    };

    CachedStats s;
    auto cit = j.find("cost_usd");
    if (cit != j.end() && cit->is_number()) s.cost_usd = cit->get<double>();
    read_u64(j, "total_tokens",  s.total_tokens);
    read_u64(j, "input_tokens",  s.input_tokens);
    read_u64(j, "output_tokens", s.output_tokens);
    auto sit = j.find("saved_at_unix");
    if (sit != j.end() && sit->is_number()) s.saved_at_unix = sit->get<int64_t>();
    return s;
}

bool StatsCache::save(const CachedStats& s) {
    std::wstring dir = AppConfigStore::data_dir();
    if (dir.empty()) return false;
    std::wstring final_path = dir + kFileName;
    std::wstring tmp_path   = dir + kFileName + L".tmp";

    nlohmann::json j;
    j["cost_usd"]      = s.cost_usd;
    j["total_tokens"]  = s.total_tokens;
    j["input_tokens"]  = s.input_tokens;
    j["output_tokens"] = s.output_tokens;
    j["saved_at_unix"] = s.saved_at_unix;
    std::string body = j.dump();

    {
        std::ofstream f(tmp_path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(body.data(), static_cast<std::streamsize>(body.size()));
        if (!f.good()) return false;
    }
    if (!MoveFileExW(tmp_path.c_str(), final_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    return true;
}

}  // namespace tokenball
