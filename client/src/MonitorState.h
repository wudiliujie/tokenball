// MonitorState.h - In-memory multi-monitor position memory (Stage I).
//
// Tracks "where the ball was last placed on each physical monitor" using the
// monitor's device name (MONITORINFOEX::szDevice, e.g. "\\.\DISPLAY1") as the
// stable key. Stage I keeps this purely in-memory; cross-process persistence
// (config.json) is Stage H's job.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <map>
#include <string>

namespace tokenball {

struct MonitorPos {
    std::wstring device_name;        // MONITORINFOEXW::szDevice
    POINT        offset_in_work_area = {0, 0};
};

class MonitorState {
public:
    // Inspect the monitor currently hosting `hwnd`. Result.device_name is
    // empty if the lookup failed (no monitor / GetMonitorInfo failed).
    MonitorPos current(HWND hwnd) const;

    // Move `hwnd` to the remembered offset on its current monitor; if no
    // record, place it at `fallback_offset` relative to the work area.
    void apply_remembered(HWND hwnd, POINT fallback_offset);

    // Record the current ball position against its current monitor.
    void remember_current(HWND hwnd);

    // React to WM_DISPLAYCHANGE: drop dead monitors from the map; if the ball
    // landed on a now-missing monitor, migrate it to a remembered alive
    // monitor (or the primary). Returns true iff the ball was moved.
    bool reconcile(HWND hwnd);

    // Stage H: persistence interop with AppConfig. Inject the previously-saved
    // map at startup; read it back at save time.
    void set_remembered(std::map<std::wstring, POINT> map) { remembered_ = std::move(map); }
    const std::map<std::wstring, POINT>& remembered() const { return remembered_; }

private:
    std::map<std::wstring, POINT> remembered_;  // device -> offset_in_work_area
};

}  // namespace tokenball
