// level_test.cpp - Linux-friendly unit test for the pure rendering helpers
// (color tier + thousands grouping). These functions live in BallLogic.h so
// they can be exercised without dragging in any Win32 header.
//
// Compile standalone:
//   g++ -std=c++17 -I client/src client/test/level_test.cpp -o level_test
#include "BallLogic.h"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

#define EXPECT(cond) do {                                                    \
    if (!(cond)) {                                                           \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++failures;                                                          \
    }                                                                        \
} while (0)

void test_compute_level() {
    using tokenball::BallLevel;
    using tokenball::compute_ball_level;

    // Below $5 -> green.
    EXPECT(compute_ball_level(0.0,   false, true) == BallLevel::Green);
    EXPECT(compute_ball_level(4.99,  false, true) == BallLevel::Green);

    // Inclusive lower bound at 5 -> yellow; below 20 stays yellow.
    EXPECT(compute_ball_level(5.0,   false, true) == BallLevel::Yellow);
    EXPECT(compute_ball_level(19.99, false, true) == BallLevel::Yellow);

    // 20 and above -> red.
    EXPECT(compute_ball_level(20.0,  false, true) == BallLevel::Red);
    EXPECT(compute_ball_level(123.4, false, true) == BallLevel::Red);

    // offline overrides every threshold.
    EXPECT(compute_ball_level(0.0,   true,  true) == BallLevel::Offline);
    EXPECT(compute_ball_level(50.0,  true,  true) == BallLevel::Offline);

    // First launch (never polled) -> offline regardless of cost.
    EXPECT(compute_ball_level(0.0,   false, false) == BallLevel::Offline);
    EXPECT(compute_ball_level(7.5,   false, false) == BallLevel::Offline);
}

void test_format_thousands() {
    using tokenball::format_thousands;
    EXPECT(format_thousands(0)        == "0");
    EXPECT(format_thousands(7)        == "7");
    EXPECT(format_thousands(99)       == "99");
    EXPECT(format_thousands(999)      == "999");
    EXPECT(format_thousands(1000)     == "1,000");
    EXPECT(format_thousands(12345)    == "12,345");
    EXPECT(format_thousands(123456)   == "123,456");
    EXPECT(format_thousands(1234567)  == "1,234,567");
    EXPECT(format_thousands(1000000)  == "1,000,000");
    EXPECT(format_thousands(46452808) == "46,452,808");
}

void test_format_compact() {
    using tokenball::format_compact;
    EXPECT(format_compact(0)              == "0");
    EXPECT(format_compact(7)              == "7");
    EXPECT(format_compact(999)            == "999");
    EXPECT(format_compact(1000)           == "1.00K");
    EXPECT(format_compact(1234)           == "1.23K");
    EXPECT(format_compact(12345)          == "12.3K");
    EXPECT(format_compact(123456)         == "123K");
    EXPECT(format_compact(1000000ULL)     == "1.00M");
    EXPECT(format_compact(46452808ULL)    == "46.5M");
    EXPECT(format_compact(140277403ULL)   == "140M");
    EXPECT(format_compact(2000000000ULL)  == "2.00B");
}

}  // namespace

int main() {
    test_compute_level();
    test_format_thousands();
    test_format_compact();
    if (failures != 0) {
        std::fprintf(stderr, "%d assertion(s) failed\n", failures);
        return 1;
    }
    std::printf("level_test: all assertions passed\n");
    return 0;
}
