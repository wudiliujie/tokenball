// MonitorState.cpp - Win32 wrapper around monitor_state_logic.h.

#include "MonitorState.h"
#include "monitor_state_logic.h"

#include <vector>

namespace tokenball {

namespace {

// Look up the monitor hosting hwnd, fill MONITORINFOEXW; return false on failure.
bool monitor_info_for(HWND hwnd, MONITORINFOEXW& out) {
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon) return false;
    out.cbSize = sizeof(MONITORINFOEXW);
    return GetMonitorInfoW(mon, &out) != 0;
}

// Enumerate all currently-attached monitors -> their device names + work areas.
struct EnumCtx {
    std::vector<std::wstring>          devices;
    std::map<std::wstring, MONITORINFOEXW> info;
};

BOOL CALLBACK enum_proc(HMONITOR mon, HDC, LPRECT, LPARAM lparam) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lparam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        std::wstring name = mi.szDevice;
        ctx->devices.push_back(name);
        ctx->info[name] = mi;
    }
    return TRUE;
}

}  // namespace

MonitorPos MonitorState::current(HWND hwnd) const {
    MonitorPos out;
    MONITORINFOEXW mi{};
    if (!monitor_info_for(hwnd, mi)) return out;

    RECT wr{};
    GetWindowRect(hwnd, &wr);
    out.device_name = mi.szDevice;
    out.offset_in_work_area.x = wr.left - mi.rcWork.left;
    out.offset_in_work_area.y = wr.top  - mi.rcWork.top;
    return out;
}

void MonitorState::apply_remembered(HWND hwnd, POINT fallback_offset) {
    MONITORINFOEXW mi{};
    if (!monitor_info_for(hwnd, mi)) return;

    POINT offset = fallback_offset;
    auto it = remembered_.find(mi.szDevice);
    if (it != remembered_.end()) offset = it->second;

    SetWindowPos(hwnd, nullptr,
                 mi.rcWork.left + offset.x,
                 mi.rcWork.top  + offset.y,
                 0, 0,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
}

void MonitorState::remember_current(HWND hwnd) {
    MonitorPos cur = current(hwnd);
    if (cur.device_name.empty()) return;
    remembered_[cur.device_name] = cur.offset_in_work_area;
}

bool MonitorState::reconcile(HWND hwnd) {
    EnumCtx ctx;
    EnumDisplayMonitors(nullptr, nullptr, &enum_proc,
                        reinterpret_cast<LPARAM>(&ctx));

    // Drop remembered entries whose monitors are no longer attached.
    auto dead = dead_devices(remembered_, ctx.devices);
    for (const auto& d : dead) remembered_.erase(d);

    MonitorPos cur = current(hwnd);
    auto pick = pick_replacement_monitor(remembered_, ctx.devices, cur.device_name);
    if (!pick.has_value()) return false;          // current device alive
    if (pick->empty()) return false;              // nothing to migrate to

    auto info_it = ctx.info.find(*pick);
    if (info_it == ctx.info.end()) return false;
    const MONITORINFOEXW& mi = info_it->second;

    POINT offset{16, 16};                         // default near top-left
    auto rem_it = remembered_.find(*pick);
    if (rem_it != remembered_.end()) offset = rem_it->second;

    SetWindowPos(hwnd, nullptr,
                 mi.rcWork.left + offset.x,
                 mi.rcWork.top  + offset.y,
                 0, 0,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    return true;
}

}  // namespace tokenball
