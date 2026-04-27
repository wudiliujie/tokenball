// BallWindow.h - GDI+ / UpdateLayeredWindow based transparent floating ball.
// Stage F: stats-driven rendering (color tiers, hover toggle, offline overlay,
// soft drop shadow).
// Stage G: right-click popup menu, refresh-timer wiring, WM_APP_STATS_*
// dispatch from the worker thread, and pluggable callbacks back to gui_main.
// Stage I: Per-Monitor DPI v2, multi-monitor position memory, fullscreen
// auto-hide, Ctrl+Alt+H toggle, fade-in/out animation.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

#include "BallLogic.h"
#include "MonitorState.h"

namespace tokenball {

// Custom messages posted by the worker thread back to the UI thread.
// Defined here (not in a private TU) so gui_main can pass the same constants
// to FetchWorker and the wndproc dispatches them correctly.
constexpr UINT WM_APP_STATS_READY        = WM_APP + 1;
constexpr UINT WM_APP_STATS_FAILED       = WM_APP + 2;
constexpr UINT WM_APP_FULLSCREEN_CHANGED = WM_APP + 3;  // wparam: 1=enter, 0=leave

// Refresh timer fires in the UI thread; handler in the wndproc converts the
// tick into FetchWorker::trigger() via the on_refresh_request callback.
constexpr UINT_PTR kRefreshTimerId = 0x7B11;
constexpr UINT_PTR kAnimTimerId    = 0x7B12;

// Hotkey id for RegisterHotKey (Ctrl+Alt+H).
constexpr int kHotkeyId = 0xB411;

class BallWindow {
public:
    using Level = BallLevel;

    struct Stats {
        double   cost_usd      = 0.0;
        uint64_t total_tokens  = 0;
        // Matches the server panel's Input / Output columns: pure prompt
        // input and response output only. Cache read / cache creation are
        // reported separately server-side and intentionally excluded here.
        uint64_t input_tokens  = 0;
        uint64_t output_tokens = 0;
        bool     offline       = false;
        // has_data=false on a fresh launch where no poll has succeeded yet.
        // In that case the numeric fields are ignored and the ball renders
        // as "--" with the offline (gray + red ring) skin.
        bool     has_data      = false;
    };

    explicit BallWindow(HINSTANCE hInst);
    ~BallWindow();

    BallWindow(const BallWindow&) = delete;
    BallWindow& operator=(const BallWindow&) = delete;

    bool create(int x, int y, int diameter = 96);
    HWND hwnd() const { return hwnd_; }

    // Stage G: WM_APP_STATS_READY is posted from the worker thread; the wndproc
    // forwards the payload here. set_stats must only ever be called on the UI
    // thread (no internal lock).
    void set_stats(const Stats& s);

    // Exposed for debug / future automation. Pure function of stats_.
    Level current_level() const;

    // ---- Stage G callbacks. Set once at startup; invoked on the UI thread.
    void on_refresh_request(std::function<void()> cb);
    void on_set_url_request(std::function<void(std::wstring url)> cb);
    void on_set_interval_request(std::function<void(int sec)> cb);
    void on_autostart_toggle_request(std::function<void(bool enable)> cb);
    void on_exit_request(std::function<void()> cb);

    // ---- Stage H persistence hooks. Both fire on the UI thread.
    // on_drag_finished_persist: invoked from WM_EXITSIZEMOVE *after* the
    // monitor_state_ has been refreshed, so gui_main can pull the latest
    // window position + monitor map and write config.json.
    void on_drag_finished_persist(std::function<void()> cb);
    // on_stats_persisted: invoked from WM_APP_STATS_READY when a fetch
    // succeeds, so gui_main can write last_stats.json without snooping
    // network internals.
    void on_stats_persisted(std::function<void(const Stats&)> cb);

    // Stage H: gui_main reads/writes monitor_state_.remembered() across save/load.
    MonitorState&       monitor_state()       { return monitor_state_; }
    const MonitorState& monitor_state() const { return monitor_state_; }

    // Push the current runtime config into the menu builder so checkmarks
    // reflect reality. Re-call on every change; the menu rebuilds at popup
    // time so this is just a state snapshot.
    void update_menu_state(int interval_sec, bool autostart, std::wstring url);

    // ---- Stage I public surface ----
    void start_fade_in();              // initial show
    void start_fade_out_and_hide();    // fullscreen / hotkey hide
    void start_fade_out_and_destroy(); // exit (replaces direct DestroyWindow)
    void show_with_fade_in();          // restore after auto-hide

    void on_fullscreen_changed(bool active);
    bool is_manually_hidden() const { return manual_hidden_; }
    void toggle_manual_hide();

    void on_dpi_changed(UINT new_dpi, const RECT& suggested);
    void on_drag_finished();
    void on_display_change();

private:
    enum class AnimState { Idle, FadeIn, FadeOut, FadeOutThenHide, FadeOutThenDestroy };

    static LRESULT CALLBACK static_wnd_proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT wnd_proc(HWND, UINT, WPARAM, LPARAM);

    void show_context_menu(int screen_x, int screen_y);
    void try_set_url_from_clipboard();

    struct TextLines {
        std::wstring primary;    // cost (default) or total tokens (hover)
        std::wstring secondary;  // ↑input  ↓output; empty when no data
    };
    TextLines    compose_lines() const;
    Level        compute_level() const;
    void         redraw();

    void start_fade(double from, double to, int ms, AnimState end_state);
    void anim_tick();
    void recompute_metrics_for_dpi(UINT new_dpi);

    HINSTANCE hinst_     = nullptr;
    HWND      hwnd_      = nullptr;
    int       diameter_  = 96;     // physical pixels at current DPI
    int       padding_   = 12;     // physical pixels at current DPI
    int       logical_diameter_ = 96;  // base @ 96 dpi
    int       logical_padding_  = 12;
    UINT      dpi_       = 96;
    bool      hover_     = false;
    bool      tracking_mouse_ = false;  // true while a TME_LEAVE is armed

    Stats     stats_{};

    // Menu state snapshot (populated by update_menu_state).
    int          menu_interval_sec_ = 60;
    bool         menu_autostart_    = false;
    std::wstring menu_url_;

    std::function<void()>                   cb_refresh_;
    std::function<void(std::wstring)>       cb_set_url_;
    std::function<void(int)>                cb_set_interval_;
    std::function<void(bool)>               cb_autostart_;
    std::function<void()>                   cb_exit_;
    // Stage H hooks (see header docs above).
    std::function<void()>                          cb_drag_persist_;
    std::function<void(const Stats&)>              cb_stats_persisted_;

    // ---- Stage I state ----
    MonitorState monitor_state_;
    bool         manual_hidden_   = false;
    bool         fs_hidden_       = false;  // hidden because of fullscreen
    AnimState    anim_state_      = AnimState::Idle;
    double       alpha_mul_       = 0.0;    // [0..1]; multiplied into PMA at render time
    DWORD        anim_start_tick_ = 0;
    int          anim_duration_ms_= 0;
    double       anim_from_       = 0.0;
    double       anim_to_         = 0.0;

    static constexpr wchar_t kClassName[] = L"TokenBallWindow";
};

}  // namespace tokenball
