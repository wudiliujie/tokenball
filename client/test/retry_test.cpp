// retry_test.cpp - Linux-friendly unit test for the Stage G backoff schedule.
// Verifies the table is exactly {0, 1000, 2000, 4000} and bounds are sane.

#include "RetrySchedule.h"

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    using namespace tokenball;

    // Per stage-G spec: 1 initial attempt + 3 retries (1s, 2s, 4s).
    assert(kMaxFetchAttempts == 4);

    assert(retry_delay_ms(0) == 0);
    assert(retry_delay_ms(1) == 1000);
    assert(retry_delay_ms(2) == 2000);
    assert(retry_delay_ms(3) == 4000);

    // Defensive: out-of-range -> 0 (caller should never invoke past the limit,
    // but a 0 keeps the wait_with_quit_check call cheap and harmless).
    assert(retry_delay_ms(-1) == 0);
    assert(retry_delay_ms(kMaxFetchAttempts) == 0);
    assert(retry_delay_ms(99) == 0);

    auto sched = backoff_schedule_ms();
    assert(sched.size() == 4);
    assert(sched[0] == 0);
    assert(sched[1] == 1000);
    assert(sched[2] == 2000);
    assert(sched[3] == 4000);

    // Geometric ratio of 2 between consecutive non-zero entries.
    for (size_t i = 2; i < sched.size(); ++i) {
        assert(sched[i] == sched[i - 1] * 2);
    }

    std::printf("retry_test ok\n");
    return 0;
}
