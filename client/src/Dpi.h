// Dpi.h - Per-Monitor DPI v2 helpers (Stage I).
//
// Why dynamic loading: Per-Monitor v2 + GetDpiForWindow / GetDpiForMonitor
// were introduced in different Windows 10 builds (1607 / 1703). Linking
// against shcore.lib would force a hard dependency that breaks 8.1 / earlier
// 10. We resolve at runtime and gracefully fall back so the exe still launches
// (System DPI, then Unaware) on older OSes.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

namespace tokenball::dpi {

enum class Mode { Unaware, System, PerMonitor, PerMonitorV2 };

inline UINT for_window(HWND hwnd) {
    using GetDpiForWindowFn = UINT (WINAPI*)(HWND);
    static auto pfn = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32"), "GetDpiForWindow"));
    if (pfn && hwnd) return pfn(hwnd);
    // Fallback: ask the screen DC. This is the system DPI, not the
    // per-monitor one, but it's better than guessing 96.
    HDC hdc = GetDC(nullptr);
    UINT v = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return v ? v : 96;
}

inline UINT for_monitor(HMONITOR hMon) {
    // GetDpiForMonitor lives in shcore.dll; load dynamically to avoid
    // shcore.lib link-time dependency.
    using GetDpiForMonitorFn = HRESULT (WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static HMODULE shcore = LoadLibraryW(L"shcore.dll");
    static auto pfn = shcore
        ? reinterpret_cast<GetDpiForMonitorFn>(
              GetProcAddress(shcore, "GetDpiForMonitor"))
        : nullptr;
    if (pfn && hMon) {
        UINT x = 96, y = 96;
        if (SUCCEEDED(pfn(hMon, 0 /*MDT_EFFECTIVE_DPI*/, &x, &y))) return x;
    }
    return 96;
}

inline int scale(int logical_px, UINT dpi) {
    return MulDiv(logical_px, static_cast<int>(dpi), 96);
}

inline Mode enable_per_monitor_v2() {
    // SetProcessDpiAwarenessContext (1703+) supports the V2 context value.
    using SetCtxFn = BOOL (WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user = GetModuleHandleW(L"user32");
    auto pSetCtx = reinterpret_cast<SetCtxFn>(
        user ? GetProcAddress(user, "SetProcessDpiAwarenessContext") : nullptr);
    if (pSetCtx) {
        // -4 == DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2; literal cast keeps
        // us building against older SDKs that lack the macro.
        if (pSetCtx(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4))) {
            return Mode::PerMonitorV2;
        }
        if (pSetCtx(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-3))) {
            return Mode::PerMonitor;
        }
    }
    // Fallback: legacy System DPI awareness (Vista+).
    using SetAwareFn = BOOL (WINAPI*)();
    auto pAware = reinterpret_cast<SetAwareFn>(
        user ? GetProcAddress(user, "SetProcessDPIAware") : nullptr);
    if (pAware && pAware()) return Mode::System;
    return Mode::Unaware;
}

}  // namespace tokenball::dpi
