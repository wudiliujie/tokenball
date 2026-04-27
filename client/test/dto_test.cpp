// dto_test.cpp - Linux-friendly unit test for parse_daily_usage.
// Compile standalone:
//   g++ -std=c++17 -I client/src -I client/third_party \
//       client/src/Dto.cpp client/test/dto_test.cpp -o dto_test
#include "Dto.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace {

int failures = 0;

#define EXPECT(cond) do {                                                    \
    if (!(cond)) {                                                           \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++failures;                                                          \
    }                                                                        \
} while (0)

void test_full_payload() {
    // Captured from a live `curl http://127.0.0.1:8787/api/usage/today`.
    const std::string body = R"({
        "date": "2026-04-23",
        "total_tokens": 46452808,
        "total_cost_usd": 46.901,
        "by_model": {
            "claude-haiku-4-5-20251001": {
                "model": "claude-haiku-4-5-20251001",
                "counts": {
                    "input_tokens": 182,
                    "output_tokens": 9773,
                    "cache_read_input_tokens": 2547346,
                    "cache_creation_input_tokens": 91849
                },
                "cost_usd": 0.4186
            },
            "claude-opus-4-7": {
                "model": "claude-opus-4-7",
                "counts": {
                    "input_tokens": 844,
                    "output_tokens": 457769,
                    "cache_read_input_tokens": 41021312,
                    "cache_creation_input_tokens": 2323733
                },
                "cost_usd": 46.4824
            }
        },
        "updated_at": "2026-04-23T22:45:35.303700661+08:00"
    })";

    auto d = tokenball::parse_daily_usage(body);
    EXPECT(d.date == "2026-04-23");
    EXPECT(d.total_tokens == 46452808ULL);
    EXPECT(std::fabs(d.total_cost_usd - 46.901) < 1e-9);
    EXPECT(d.by_model.size() == 2);
    EXPECT(!d.updated_at.empty());

    const auto& opus = d.by_model.at("claude-opus-4-7");
    EXPECT(opus.model == "claude-opus-4-7");
    EXPECT(opus.counts.input == 844ULL);
    EXPECT(opus.counts.output == 457769ULL);
    EXPECT(opus.counts.cache_read == 41021312ULL);
    EXPECT(opus.counts.cache_creation == 2323733ULL);
    EXPECT(std::fabs(opus.cost_usd - 46.4824) < 1e-9);

    const auto& haiku = d.by_model.at("claude-haiku-4-5-20251001");
    EXPECT(haiku.counts.input == 182ULL);
    EXPECT(haiku.counts.output == 9773ULL);
    EXPECT(haiku.counts.cache_read == 2547346ULL);
    EXPECT(haiku.counts.cache_creation == 91849ULL);
    EXPECT(std::fabs(haiku.cost_usd - 0.4186) < 1e-9);
}

void test_empty_by_model_ok() {
    const std::string body = R"({
        "date": "2026-04-23",
        "total_tokens": 0,
        "total_cost_usd": 0,
        "by_model": {},
        "updated_at": "2026-04-23T00:00:00Z"
    })";
    auto d = tokenball::parse_daily_usage(body);
    EXPECT(d.total_tokens == 0ULL);
    EXPECT(d.total_cost_usd == 0.0);
    EXPECT(d.by_model.empty());
}

void test_missing_field_throws() {
    const std::string body = R"({
        "date": "2026-04-23",
        "total_cost_usd": 1.0,
        "by_model": {}
    })";
    bool threw = false;
    try {
        tokenball::parse_daily_usage(body);
    } catch (const std::runtime_error& e) {
        threw = true;
        std::string msg = e.what();
        EXPECT(msg.find("total_tokens") != std::string::npos);
    }
    EXPECT(threw);
}

void test_invalid_json_throws() {
    bool threw = false;
    try {
        tokenball::parse_daily_usage("{not json");
    } catch (const std::runtime_error& e) {
        threw = true;
        std::string msg = e.what();
        EXPECT(msg.find("invalid json") != std::string::npos);
    }
    EXPECT(threw);
}

void test_missing_inner_counts_throws() {
    // by_model entry without counts.cache_read_input_tokens.
    const std::string body = R"({
        "date": "2026-04-23",
        "total_tokens": 1,
        "total_cost_usd": 0.5,
        "by_model": {
            "x": {
                "model": "x",
                "counts": {
                    "input_tokens": 1,
                    "output_tokens": 1,
                    "cache_creation_input_tokens": 1
                },
                "cost_usd": 0.5
            }
        }
    })";
    bool threw = false;
    try {
        tokenball::parse_daily_usage(body);
    } catch (const std::runtime_error& e) {
        threw = true;
        std::string msg = e.what();
        EXPECT(msg.find("cache_read_input_tokens") != std::string::npos);
    }
    EXPECT(threw);
}

}  // namespace

int main() {
    test_full_payload();
    test_empty_by_model_ok();
    test_missing_field_throws();
    test_invalid_json_throws();
    test_missing_inner_counts_throws();

    if (failures != 0) {
        std::fprintf(stderr, "%d assertion(s) failed\n", failures);
        return 1;
    }
    std::printf("dto_test: all assertions passed\n");
    return 0;
}
