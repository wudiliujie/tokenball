// gui_main.cpp - Stage G + H entry point.
//
// Wires together: BallWindow (UI) + FetchWorker (background HTTP) + a
// SetTimer-based refresh tick + the right-click menu callbacks.
//
// Stage I additions:
//   - Per-Monitor v2 awareness via dpi::enable_per_monitor_v2()
//   - Ctrl+Alt+H global hotkey via RegisterHotKey on the ball hwnd
//   - FullscreenWatcher posts WM_APP_FULLSCREEN_CHANGED back to the wndproc
//   - Exit goes through start_fade_out_and_destroy() instead of WM_CLOSE,
//     so the fade-out tail animates before WM_DESTROY fires
//
// Stage H additions:
//   - AppConfigStore::load() at startup; CLI flags override persisted values
//   - On first run only, push cfg.autostart -> registry; otherwise registry wins
//   - StatsCache::load() seeds the ball with the last known number, marked
//     offline until the first live poll lands
//   - Every menu / drag / stats change writes config.json (atomic) so a hard
//     kill never loses the user's latest configuration
//
// CLI flags (all override the persisted config):
//   --server <url>          server URL
//   --interval <sec>        refresh interval (5..86400)
//   --no-autostart          skip touching HKCU\...\Run on startup
//   --no-demo               accepted for backward compat; the demo timer is gone

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <string>

#include "AppConfig.h"
#include "Autostart.h"
#include "BallWindow.h"
#include "Dpi.h"
#include "FullscreenWatcher.h"
#include "StatsCache.h"
#include "Worker.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")

namespace {

// Global namespace mutex so a non-elevated and an elevated instance still
// collide; ERROR_ALREADY_EXISTS surfaces immediately after CreateMutexW.
constexpr wchar_t kSingletonMutex[] = L"Global\\TokenBallSingleton";

// In-memory mirror of the persisted config + the runtime handles save_now()
// needs to flush. Lives on the wWinMain stack and is referenced by the
// callbacks via a captured `&` reference.
struct RuntimeState {
    tokenball::AppConfig          cfg;
    tokenball::BallWindow*        ball   = nullptr;
    tokenball::FetchWorker*       worker = nullptr;
};

RuntimeState* g_state = nullptr;

// CLI overrides take precedence over persisted config. Returns true if any
// flag was applied (only used for diagnostics; behavior identical either way).
void apply_cli_overrides(tokenball::AppConfig& cfg, bool& cli_no_autostart) {
    cli_no_autostart = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--server") == 0 && i + 1 < argc) {
            cfg.server_url = argv[++i];
        } else if (std::wcscmp(argv[i], L"--interval") == 0 && i + 1 < argc) {
            int v = _wtoi(argv[++i]);
            if (v >= 5 && v <= 86400) cfg.refresh_interval_sec = v;
        } else if (std::wcscmp(argv[i], L"--no-autostart") == 0) {
            cli_no_autostart = true;
        }
        // --no-demo accepted but no-op (the demo timer is gone).
    }
    LocalFree(argv);
}

void save_now() {
    if (!g_state) return;
    if (!tokenball::AppConfigStore::save(g_state->cfg)) {
        OutputDebugStringW(L"[TokenBall] AppConfigStore::save failed\n");
    }
}

// Refresh the cached monitor map + window position from live state, then
// flush config.json. Called on drag-end, menu changes, autostart toggle, etc.
void snapshot_window_pos_and_save() {
    if (!g_state || !g_state->ball) return;
    g_state->cfg.monitor_positions = g_state->ball->monitor_state().remembered();
    RECT rc{};
    if (GetWindowRect(g_state->ball->hwnd(), &rc)) {
        g_state->cfg.window_x = rc.left;
        g_state->cfg.window_y = rc.top;
    }
    save_now();
}

void sync_menu_state() {
    if (g_state && g_state->ball) {
        g_state->ball->update_menu_state(g_state->cfg.refresh_interval_sec,
                                         g_state->cfg.autostart,
                                         g_state->cfg.server_url);
    }
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // Stage I: declare per-monitor v2 BEFORE any HWND or HDC work, otherwise
    // the awareness mode of the first window we touch is locked to System.
    tokenball::dpi::enable_per_monitor_v2();

    HANDLE singleton = CreateMutexW(nullptr, TRUE, kSingletonMutex);
    if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (singleton) CloseHandle(singleton);
        return 0;
    }

    Gdiplus::GdiplusStartupInput startup_input;
    ULONG_PTR gdiplus_token = 0;
    if (Gdiplus::GdiplusStartup(&gdiplus_token, &startup_input, nullptr) != Gdiplus::Ok) {
        ReleaseMutex(singleton);
        CloseHandle(singleton);
        return 1;
    }

    int exit_code = 0;
    {
        RuntimeState state;
        bool first_run = false;
        state.cfg = tokenball::AppConfigStore::load(&first_run);

        bool cli_no_autostart = false;
        apply_cli_overrides(state.cfg, cli_no_autostart);

        // Autostart reconciliation policy:
        //   - first run: cfg.autostart (the default = false; CLI cannot enable
        //     it but can suppress the read) -> registry, then mirror back.
        //   - subsequent runs: registry is the source of truth so external edits
        //     (e.g. user removing the entry via Task Manager) are respected.
        if (cli_no_autostart) {
            // Test/install path: do not touch the registry, accept it as-is.
            state.cfg.autostart = tokenball::autostart::is_enabled();
        } else if (first_run) {
            tokenball::autostart::set(state.cfg.autostart);
        } else {
            state.cfg.autostart = tokenball::autostart::is_enabled();
        }

        g_state = &state;

        tokenball::BallWindow ball(hInstance);
        if (!ball.create(state.cfg.window_x, state.cfg.window_y, 96)) {
            exit_code = 2;
        } else {
            state.ball = &ball;

            // Stage H: replay multi-monitor map + last_stats before the worker
            // can stomp them. apply_remembered uses the saved fallback so a
            // single-monitor cold start still lands at the configured x/y.
            ball.monitor_state().set_remembered(state.cfg.monitor_positions);
            POINT fallback{state.cfg.window_x, state.cfg.window_y};
            ball.monitor_state().apply_remembered(ball.hwnd(), fallback);

            if (auto cached = tokenball::StatsCache::load()) {
                tokenball::BallWindow::Stats s;
                s.cost_usd      = cached->cost_usd;
                s.total_tokens  = cached->total_tokens;
                s.input_tokens  = cached->input_tokens;
                s.output_tokens = cached->output_tokens;
                s.offline       = true;       // marked offline until the first poll
                s.has_data      = true;
                ball.set_stats(s);
            } else {
                ball.set_stats({});
            }

            if (!RegisterHotKey(ball.hwnd(), tokenball::kHotkeyId,
                                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H')) {
                MessageBoxW(nullptr,
                            L"Ctrl+Alt+H 注册失败（可能已被其他程序占用），"
                            L"快捷键隐藏功能不可用。",
                            L"TokenBall", MB_OK | MB_ICONINFORMATION);
            }

            tokenball::FullscreenWatcher fsw(ball.hwnd(), [](bool fs) {
                if (g_state && g_state->ball) {
                    PostMessageW(g_state->ball->hwnd(),
                                 tokenball::WM_APP_FULLSCREEN_CHANGED,
                                 fs ? 1 : 0, 0);
                }
            });
            fsw.start();

            tokenball::FetchWorker worker(ball.hwnd(),
                                          tokenball::WM_APP_STATS_READY,
                                          tokenball::WM_APP_STATS_FAILED);
            worker.set_url(state.cfg.server_url);
            worker.start();
            state.worker = &worker;

            // ---- Wire menu callbacks (all run on the UI thread). ----
            ball.on_refresh_request([] {
                if (g_state && g_state->worker) g_state->worker->trigger();
            });
            ball.on_set_url_request([](std::wstring url) {
                if (!g_state || !g_state->worker) return;
                g_state->cfg.server_url = std::move(url);
                g_state->worker->set_url(g_state->cfg.server_url);
                sync_menu_state();
                save_now();
                g_state->worker->trigger();      // try the new URL right away
            });
            ball.on_set_interval_request([&ball](int sec) {
                if (!g_state) return;
                g_state->cfg.refresh_interval_sec = sec;
                KillTimer(ball.hwnd(), tokenball::kRefreshTimerId);
                SetTimer(ball.hwnd(), tokenball::kRefreshTimerId,
                         static_cast<UINT>(sec) * 1000U, nullptr);
                sync_menu_state();
                save_now();
            });
            ball.on_autostart_toggle_request([](bool enable) {
                if (!g_state) return;
                if (tokenball::autostart::set(enable)) {
                    g_state->cfg.autostart = enable;
                }
                sync_menu_state();
                save_now();
            });
            ball.on_exit_request([&ball] {
                // Flush once more before the fade tail starts; safer than
                // chasing every transient state change during shutdown.
                snapshot_window_pos_and_save();
                ball.start_fade_out_and_destroy();
            });

            // Stage H persistence hooks.
            ball.on_drag_finished_persist([] { snapshot_window_pos_and_save(); });
            ball.on_stats_persisted([](const tokenball::BallWindow::Stats& s) {
                tokenball::CachedStats c;
                c.cost_usd      = s.cost_usd;
                c.total_tokens  = s.total_tokens;
                c.input_tokens  = s.input_tokens;
                c.output_tokens = s.output_tokens;
                c.saved_at_unix = static_cast<int64_t>(std::time(nullptr));
                tokenball::StatsCache::save(c);  // best effort; ignore failure
            });

            sync_menu_state();
            SetTimer(ball.hwnd(), tokenball::kRefreshTimerId,
                     static_cast<UINT>(state.cfg.refresh_interval_sec) * 1000U, nullptr);

            ball.start_fade_in();

            if (!state.cfg.server_url.empty()) worker.trigger();

            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            exit_code = static_cast<int>(msg.wParam);

            KillTimer(ball.hwnd(), tokenball::kRefreshTimerId);
            fsw.stop();
            worker.stop();
            state.worker = nullptr;
            state.ball   = nullptr;
            g_state      = nullptr;
        }
    }

    Gdiplus::GdiplusShutdown(gdiplus_token);
    ReleaseMutex(singleton);
    CloseHandle(singleton);
    return exit_code;
}
