// monitor_state_logic.h - Pure logic for multi-monitor position memory.
//
// Win32-free so the policy can be exercised on the Linux dev box without
// stubbing out HMONITOR / EnumDisplayMonitors. The Windows wrapper
// (MonitorState in MonitorState.{h,cpp}) handles the hwnd/HMONITOR plumbing
// and delegates the "should I migrate, and where?" decision to here.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tokenball {

// Pick a replacement monitor when the ball's current monitor disappeared.
//
// Returns:
//   nullopt          - current_device still alive, no migration needed
//   some("")         - alive_devices is empty; caller should defer
//   some("name")     - migrate to this device (caller resolves offset)
//
// Selection policy when migrating:
//   1. Prefer an alive device that we have a remembered position for (so the
//      ball lands somewhere the user has previously approved).
//   2. Else, the first alive device (caller falls back to default offset).
template <typename PointT>
inline std::optional<std::wstring> pick_replacement_monitor(
        const std::map<std::wstring, PointT>& remembered,
        const std::vector<std::wstring>& alive_devices,
        const std::wstring& current_device) {
    for (const auto& d : alive_devices) {
        if (d == current_device) return std::nullopt;
    }
    if (alive_devices.empty()) return std::wstring{};
    for (const auto& d : alive_devices) {
        if (remembered.find(d) != remembered.end()) return d;
    }
    return alive_devices.front();
}

// Remembered device names that no longer correspond to a live monitor.
// Caller prunes these from its own map; broken out so the rule is testable
// without poking at the std::map directly.
template <typename PointT>
inline std::vector<std::wstring> dead_devices(
        const std::map<std::wstring, PointT>& remembered,
        const std::vector<std::wstring>& alive_devices) {
    std::vector<std::wstring> out;
    for (const auto& kv : remembered) {
        bool alive = false;
        for (const auto& d : alive_devices) {
            if (d == kv.first) { alive = true; break; }
        }
        if (!alive) out.push_back(kv.first);
    }
    return out;
}

}  // namespace tokenball
