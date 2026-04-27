// FullscreenWatcher.cpp

#include "FullscreenWatcher.h"

#include <cwchar>

namespace tokenball {

FullscreenWatcher* FullscreenWatcher::g_instance_ = nullptr;

FullscreenWatcher::FullscreenWatcher(HWND own_hwnd, Callback cb)
    : own_hwnd_(own_hwnd), cb_(std::move(cb)) {}

FullscreenWatcher::~FullscreenWatcher() { stop(); }

void FullscreenWatcher::start() {
    if (hook_) return;
    g_instance_ = this;
    hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                            nullptr, &FullscreenWatcher::on_event, 0, 0,
                            WINEVENT_OUTOFCONTEXT);
}

void FullscreenWatcher::stop() {
    if (hook_) {
        UnhookWinEvent(hook_);
        hook_ = nullptr;
    }
    if (g_instance_ == this) g_instance_ = nullptr;
}

void CALLBACK FullscreenWatcher::on_event(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                          LONG idObject, LONG idChild, DWORD, DWORD) {
    if (event != EVENT_SYSTEM_FOREGROUND) return;
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    if (!g_instance_) return;
    g_instance_->handle(hwnd);
}

bool FullscreenWatcher::is_shell_window(HWND hwnd) {
    wchar_t cls[64] = {0};
    if (!GetClassNameW(hwnd, cls, 64)) return false;
    // Progman / WorkerW are the desktop / wallpaper hosts; treat as
    // non-fullscreen so Win+D / desktop focus doesn't keep the ball hidden.
    return std::wcscmp(cls, L"Progman") == 0
        || std::wcscmp(cls, L"WorkerW") == 0;
}

bool FullscreenWatcher::is_fullscreen(HWND hwnd) {
    if (!hwnd) return false;
    if (is_shell_window(hwnd)) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon) return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;

    // Compare to rcMonitor (covers the taskbar) — true fullscreen apps render
    // edge-to-edge. A maximized window stops at rcWork, so this filter
    // intentionally lets us NOT auto-hide for maximized normal windows.
    return wr.left  <= mi.rcMonitor.left
        && wr.top   <= mi.rcMonitor.top
        && wr.right >= mi.rcMonitor.right
        && wr.bottom>= mi.rcMonitor.bottom;
}

void FullscreenWatcher::handle(HWND fg) {
    if (fg == own_hwnd_) return;            // ignore our own activations
    bool fs = is_fullscreen(fg);
    if (fs == last_state_) return;          // no transition
    last_state_ = fs;
    if (cb_) cb_(fs);
}

}  // namespace tokenball
