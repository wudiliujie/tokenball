// FullscreenWatcher.h - SetWinEventHook-based fullscreen detector (Stage I).
//
// Listens for foreground-window changes; when the new foreground window
// covers the entirety of its monitor (rcMonitor, NOT rcWork), it invokes the
// callback with `true`. When the foreground returns to a non-fullscreen
// window, callback fires with `false`.
//
// Threading: WINEVENT_OUTOFCONTEXT means the callback runs on the thread
// that registered the hook (must be a message-pumping thread). The watcher
// must NOT call ShowWindow / paint / etc. directly inside the callback;
// instead the caller's lambda PostMessages a private WM_APP message back to
// the BallWindow's wndproc.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <functional>

namespace tokenball {

class FullscreenWatcher {
public:
    using Callback = std::function<void(bool fullscreen_active)>;

    FullscreenWatcher(HWND own_hwnd, Callback cb);
    ~FullscreenWatcher();

    FullscreenWatcher(const FullscreenWatcher&) = delete;
    FullscreenWatcher& operator=(const FullscreenWatcher&) = delete;

    void start();
    void stop();

private:
    static void CALLBACK on_event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void handle(HWND foreground);
    static bool is_fullscreen(HWND hwnd);
    static bool is_shell_window(HWND hwnd);

    HWND          own_hwnd_;
    Callback      cb_;
    HWINEVENTHOOK hook_       = nullptr;
    bool          last_state_ = false;

    // OUTOFCONTEXT callbacks have no userdata pointer; we route through this.
    static FullscreenWatcher* g_instance_;
};

}  // namespace tokenball
