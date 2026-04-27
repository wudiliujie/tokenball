// monitor_state_test.cpp - Linux-side coverage for the monitor migration policy.
//
// Win32-free: we exercise pick_replacement_monitor + dead_devices, the two
// rules that drive MonitorState::reconcile on Windows. The Win32 wrapper
// (HMONITOR / EnumDisplayMonitors / SetWindowPos) is "to verify on Windows".

#include "monitor_state_logic.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

using tokenball::pick_replacement_monitor;
using tokenball::dead_devices;

struct Pt { long x, y; };  // stand-in for Win32 POINT

static int failures = 0;
#define EXPECT(cond) do { \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } \
} while (0)

int main() {
    using Map = std::map<std::wstring, Pt>;

    // --- Case 1: current monitor still alive -> no migration. ---
    {
        Map remembered{
            {L"\\\\.\\DISPLAY1", {100, 100}},
            {L"\\\\.\\DISPLAY2", {500, 500}},
        };
        std::vector<std::wstring> alive{L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY2"};
        auto pick = pick_replacement_monitor(remembered, alive, L"\\\\.\\DISPLAY1");
        EXPECT(!pick.has_value());
    }

    // --- Case 2: current monitor gone, prefer remembered alive monitor. ---
    {
        Map remembered{
            {L"\\\\.\\DISPLAY2", {300, 200}},   // alive + remembered
            {L"\\\\.\\DISPLAY9", {0, 0}},       // dead (test pruning below)
        };
        std::vector<std::wstring> alive{L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY2"};
        auto pick = pick_replacement_monitor(remembered, alive, L"\\\\.\\DISPLAY9");
        EXPECT(pick.has_value());
        EXPECT(*pick == L"\\\\.\\DISPLAY2");
    }

    // --- Case 3: current gone, no remembered match -> first alive device. ---
    {
        Map remembered{};
        std::vector<std::wstring> alive{L"\\\\.\\DISPLAY7", L"\\\\.\\DISPLAY8"};
        auto pick = pick_replacement_monitor(remembered, alive, L"\\\\.\\DISPLAY9");
        EXPECT(pick.has_value());
        EXPECT(*pick == L"\\\\.\\DISPLAY7");
    }

    // --- Case 4: current gone, no live monitors at all -> defer (empty string). ---
    {
        Map remembered{{L"\\\\.\\DISPLAY1", {0, 0}}};
        std::vector<std::wstring> alive;
        auto pick = pick_replacement_monitor(remembered, alive, L"\\\\.\\DISPLAY1");
        EXPECT(pick.has_value());
        EXPECT(pick->empty());
    }

    // --- Case 5: prefer-remembered when multiple alive devices exist, only some
    //            of which we have records for. ---
    {
        Map remembered{{L"\\\\.\\DISPLAY3", {10, 10}}};
        std::vector<std::wstring> alive{
            L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY3", L"\\\\.\\DISPLAY5"};
        auto pick = pick_replacement_monitor(remembered, alive, L"\\\\.\\DISPLAYX");
        EXPECT(pick.has_value());
        EXPECT(*pick == L"\\\\.\\DISPLAY3");  // skipped DISPLAY1, picked remembered
    }

    // --- dead_devices: returns names in remembered but missing from alive. ---
    {
        Map remembered{
            {L"\\\\.\\DISPLAY1", {0, 0}},
            {L"\\\\.\\DISPLAY2", {0, 0}},
            {L"\\\\.\\DISPLAY9", {0, 0}},
        };
        std::vector<std::wstring> alive{L"\\\\.\\DISPLAY1"};
        auto dead = dead_devices(remembered, alive);
        EXPECT(dead.size() == 2);
        bool found2 = false, found9 = false;
        for (const auto& d : dead) {
            if (d == L"\\\\.\\DISPLAY2") found2 = true;
            if (d == L"\\\\.\\DISPLAY9") found9 = true;
        }
        EXPECT(found2 && found9);
    }

    // --- dead_devices: empty input -> empty output. ---
    {
        Map remembered;
        std::vector<std::wstring> alive{L"\\\\.\\DISPLAY1"};
        auto dead = dead_devices(remembered, alive);
        EXPECT(dead.empty());
    }

    if (failures == 0) {
        std::printf("monitor_state_test: OK\n");
        return 0;
    }
    std::printf("monitor_state_test: %d failures\n", failures);
    return 1;
}
