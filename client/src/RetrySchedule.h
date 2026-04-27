// RetrySchedule.h - Header-only exponential backoff schedule used by FetchWorker.
// Extracted so the table can be unit-tested on Linux without WinHTTP.
//
// Sequence: first attempt has zero delay; retries delay 1s, 2s, 4s.
// Total per round = 4 attempts (1 initial + 3 retries).
#pragma once

#include <cstddef>
#include <vector>

namespace tokenball {

constexpr int kMaxFetchAttempts = 4;  // 1 initial + 3 retries

// Returns delay in milliseconds before attempt index `i` (0-based).
// i==0 -> 0 (run immediately). i==1..3 -> 1000, 2000, 4000.
// i out-of-range -> 0 (caller should not call past the limit).
constexpr int retry_delay_ms(int attempt_idx) {
    if (attempt_idx <= 0 || attempt_idx >= kMaxFetchAttempts) return 0;
    int v = 1;
    for (int k = 1; k < attempt_idx; ++k) v *= 2;
    return v * 1000;
}

// Materialize the full schedule. Useful for unit tests and explicit iteration.
inline std::vector<int> backoff_schedule_ms() {
    std::vector<int> out;
    out.reserve(kMaxFetchAttempts);
    for (int i = 0; i < kMaxFetchAttempts; ++i) out.push_back(retry_delay_ms(i));
    return out;
}

}  // namespace tokenball
