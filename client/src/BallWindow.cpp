// BallWindow.cpp - GDI+ premultiplied-alpha layered window pipeline.
//
// Why UpdateLayeredWindow + 32-bpp DIB instead of WS_EX_LAYERED + SetLayeredWindowAttributes:
//   The latter only supports a single chroma key or uniform alpha. Round shapes
//   with anti-aliased edges plus a soft drop shadow need per-pixel alpha, which
//   UpdateLayeredWindow (ULW_ALPHA) provides via a premultiplied-alpha BGRA bitmap.
//   Every pixel's RGB channel must already be multiplied by its alpha
//   (R = R*A/255) or the desktop compositor will ghost a halo around translucent
//   edges.

#include "BallWindow.h"

#include <objidl.h>  // IStream forward decl needed by gdiplus headers
#include <gdiplus.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>
#include <utility>

#include "Dpi.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")

// ---- Menu command IDs (Stage G). Local to BallWindow's wndproc. -------------
namespace {
constexpr UINT IDM_REFRESH        = 0x9001;
constexpr UINT IDM_SET_URL        = 0x9002;
constexpr UINT IDM_AUTOSTART      = 0x9003;
constexpr UINT IDM_EXIT           = 0x9004;
constexpr UINT IDM_INTERVAL_BASE  = 0x9100;  // +0..+4 -> 15/30/60/120/300s
constexpr int  kIntervalChoices[] = {15, 30, 60, 120, 300};
constexpr int  kIntervalChoicesN  = sizeof(kIntervalChoices) / sizeof(kIntervalChoices[0]);
}  // namespace

namespace tokenball {

constexpr wchar_t BallWindow::kClassName[];

namespace {

struct Rgb { unsigned char r, g, b; };

// Green-forward palette: the three tiers all sit in the green family, and
// differentiate via brightness + saturation rather than hue — safe is a
// bright seafoam, mid leans toward pear/lime, alert is a deep forest/pine.
// Keeps the "calm, expensive" glass look the user liked, just greener.
// Reference: user-supplied apple/lime green ball render.
constexpr Rgb kGreen   {185, 240, 120};  // bright pastel lime
constexpr Rgb kYellow  {155, 225,  80};  // mid lime
constexpr Rgb kRed     {125, 215,  55};  // vivid apple / chartreuse
constexpr Rgb kOffline {170, 185, 170};  // pale green-tinted gray
constexpr Rgb kRing    {100, 170,  60};  // offline ring: deep lime

// Body opacity. Bumped up from 155 so the vivid lime reads saturated on
// dark desktops (translucency was washing out the hue).
constexpr unsigned char kFillAlpha = 205;

Rgb pick_color(BallLevel lvl) {
    switch (lvl) {
        case BallLevel::Green:   return kGreen;
        case BallLevel::Yellow:  return kYellow;
        case BallLevel::Red:     return kRed;
        case BallLevel::Offline: return kOffline;
    }
    return kOffline;
}

}  // namespace

BallWindow::BallWindow(HINSTANCE hInst) : hinst_(hInst) {}

BallWindow::~BallWindow() {
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
}

bool BallWindow::create(int x, int y, int diameter) {
    logical_diameter_ = diameter;
    logical_padding_  = 12;
    diameter_ = logical_diameter_;     // refined after we learn the real DPI
    padding_  = logical_padding_;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &BallWindow::static_wnd_proc;
    wc.hInstance     = hinst_;
    wc.hCursor       = LoadCursor(nullptr, IDC_HAND);
    wc.lpszClassName = kClassName;

    if (!RegisterClassExW(&wc)) {
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) return false;
    }

    // Initial size at logical metrics; we'll resize once GetDpiForWindow
    // reports the real per-monitor DPI of the spawn position.
    const int total = diameter_ + padding_ * 2;
    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kClassName, L"TokenBall",
        WS_POPUP,
        x, y, total, total,
        nullptr, nullptr, hinst_, this);

    if (!hwnd_) return false;

    // Sync to the actual DPI of the monitor we landed on.
    dpi_ = dpi::for_window(hwnd_);
    recompute_metrics_for_dpi(dpi_);
    const int t2 = diameter_ + padding_ * 2;
    SetWindowPos(hwnd_, nullptr, 0, 0, t2, t2,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

    // Start fully transparent; gui_main calls start_fade_in() right after.
    alpha_mul_ = 0.0;
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    redraw();
    return true;
}

void BallWindow::recompute_metrics_for_dpi(UINT new_dpi) {
    dpi_ = new_dpi ? new_dpi : 96;
    diameter_ = dpi::scale(logical_diameter_, dpi_);
    padding_  = dpi::scale(logical_padding_,  dpi_);
}

void BallWindow::set_stats(const Stats& s) {
    stats_ = s;
    if (hwnd_) redraw();
}

BallWindow::Level BallWindow::current_level() const {
    return compute_level();
}

void BallWindow::on_refresh_request(std::function<void()> cb) {
    cb_refresh_ = std::move(cb);
}
void BallWindow::on_set_url_request(std::function<void(std::wstring)> cb) {
    cb_set_url_ = std::move(cb);
}
void BallWindow::on_set_interval_request(std::function<void(int)> cb) {
    cb_set_interval_ = std::move(cb);
}
void BallWindow::on_autostart_toggle_request(std::function<void(bool)> cb) {
    cb_autostart_ = std::move(cb);
}
void BallWindow::on_exit_request(std::function<void()> cb) {
    cb_exit_ = std::move(cb);
}
void BallWindow::on_drag_finished_persist(std::function<void()> cb) {
    cb_drag_persist_ = std::move(cb);
}
void BallWindow::on_stats_persisted(std::function<void(const Stats&)> cb) {
    cb_stats_persisted_ = std::move(cb);
}

void BallWindow::update_menu_state(int interval_sec, bool autostart, std::wstring url) {
    menu_interval_sec_ = interval_sec;
    menu_autostart_    = autostart;
    menu_url_          = std::move(url);
}

void BallWindow::show_context_menu(int screen_x, int screen_y) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    HMENU sub_interval = CreatePopupMenu();
    for (int i = 0; i < kIntervalChoicesN; ++i) {
        wchar_t label[16];
        std::swprintf(label, 16, L"%d s", kIntervalChoices[i]);
        UINT flags = MF_STRING;
        if (kIntervalChoices[i] == menu_interval_sec_) flags |= MF_CHECKED;
        AppendMenuW(sub_interval, flags, IDM_INTERVAL_BASE + i, label);
    }

    AppendMenuW(menu, MF_STRING, IDM_REFRESH, L"立即刷新");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_interval), L"刷新间隔");
    // Clipboard-mode URL setter; stage H/I may upgrade to a real input dialog.
    AppendMenuW(menu, MF_STRING, IDM_SET_URL,
                menu_url_.empty()
                  ? L"从剪贴板设置服务端 URL...  (当前未配置)"
                  : L"从剪贴板设置服务端 URL...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (menu_autostart_ ? MF_CHECKED : 0),
                IDM_AUTOSTART, L"开机自启");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");

    // SetForegroundWindow before TrackPopupMenu, otherwise the menu won't
    // dismiss when the user clicks elsewhere (classic Win32 popup gotcha).
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(menu,
                              TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              screen_x, screen_y, 0, hwnd_, nullptr);
    DestroyMenu(menu);

    if (cmd == 0) return;
    if (cmd == IDM_REFRESH) {
        if (cb_refresh_) cb_refresh_();
    } else if (cmd == IDM_SET_URL) {
        try_set_url_from_clipboard();
    } else if (cmd == IDM_AUTOSTART) {
        if (cb_autostart_) cb_autostart_(!menu_autostart_);
    } else if (cmd == IDM_EXIT) {
        if (cb_exit_) cb_exit_();
        else PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    } else if (cmd >= IDM_INTERVAL_BASE && cmd < IDM_INTERVAL_BASE + kIntervalChoicesN) {
        int idx = static_cast<int>(cmd - IDM_INTERVAL_BASE);
        if (cb_set_interval_) cb_set_interval_(kIntervalChoices[idx]);
    }
}

void BallWindow::try_set_url_from_clipboard() {
    // Clipboard-mode chosen over a custom EDIT dialog to keep stage G code
    // small (no HWND lifetime for a modeless input box, no .rc resources).
    // Stage H/I is welcome to replace this with a proper input window.
    if (!OpenClipboard(hwnd_)) {
        MessageBoxW(hwnd_, L"无法访问剪贴板", L"TokenBall", MB_OK | MB_ICONWARNING);
        return;
    }
    std::wstring url;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        auto* p = static_cast<const wchar_t*>(GlobalLock(hData));
        if (p) {
            url = p;
            GlobalUnlock(hData);
        }
    } else {
        // Fall back to ANSI if Unicode unavailable.
        hData = GetClipboardData(CF_TEXT);
        if (hData) {
            auto* p = static_cast<const char*>(GlobalLock(hData));
            if (p) {
                std::string s(p);
                url.assign(s.begin(), s.end());
                GlobalUnlock(hData);
            }
        }
    }
    CloseClipboard();

    // Trim leading/trailing whitespace + line breaks (browser copy noise).
    auto is_ws = [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
    };
    while (!url.empty() && is_ws(url.front())) url.erase(url.begin());
    while (!url.empty() && is_ws(url.back()))  url.pop_back();

    if (url.empty() ||
        (url.compare(0, 7,  L"http://")  != 0 &&
         url.compare(0, 8,  L"https://") != 0)) {
        MessageBoxW(hwnd_,
                    L"剪贴板内容不是合法的 http(s):// URL，未应用。",
                    L"TokenBall",
                    MB_OK | MB_ICONWARNING);
        return;
    }
    if (cb_set_url_) cb_set_url_(url);
    std::wstring info = L"已应用 URL:\n" + url;
    MessageBoxW(hwnd_, info.c_str(), L"TokenBall", MB_OK | MB_ICONINFORMATION);
}

BallWindow::Level BallWindow::compute_level() const {
    return compute_ball_level(stats_.cost_usd, stats_.offline, stats_.has_data);
}

BallWindow::TextLines BallWindow::compose_lines() const {
    TextLines out;
    if (!stats_.has_data) {
        // Truly never polled yet, or the cache is empty. Secondary stays blank
        // so the ball looks clean rather than "-- / ↑0  ↓0".
        out.primary = L"--";
        return out;
    }

    if (hover_) {
        // Hover: trade the dollar headline for the full input-token count
        // (thousands-grouped so it reads as a real number, not a K/M blob).
        // Input is what you "spend" by feeding context to the model, which is
        // more actionable than the grand total.
        out.primary = format_thousands_w(stats_.input_tokens);
    } else {
        wchar_t buf[32];
        std::swprintf(buf, sizeof(buf) / sizeof(wchar_t), L"$%.2f", stats_.cost_usd);
        out.primary = buf;
    }

    // Secondary line: compact IN/OUT split. Skipped only if the server gave
    // us zeros (very fresh day, or a cache predating the field) to avoid
    // drawing a meaningless "↑0  ↓0".
    if (stats_.input_tokens != 0 || stats_.output_tokens != 0) {
        out.secondary = L"↑ " + format_compact_w(stats_.input_tokens) +
                        L"  ↓ " + format_compact_w(stats_.output_tokens);
    }
    return out;
}

LRESULT CALLBACK BallWindow::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    BallWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<BallWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<BallWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->wnd_proc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT BallWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: {
            // Whole-window drag, EXCEPT we must let WM_RBUTTONUP through. Returning
            // HTCAPTION on right-click would route the event to the non-client
            // path and the popup menu would never fire. So check the mouse button
            // state and return HTCLIENT when the right button is involved.
            if (GetAsyncKeyState(VK_RBUTTON) & 0x8000) return HTCLIENT;
            return HTCAPTION;
        }

        case WM_RBUTTONUP: {
            POINT pt;
            GetCursorPos(&pt);
            show_context_menu(pt.x, pt.y);
            return 0;
        }

        case WM_TIMER:
            if (wp == kRefreshTimerId) {
                if (cb_refresh_) cb_refresh_();
                return 0;
            }
            if (wp == kAnimTimerId) {
                anim_tick();
                return 0;
            }
            break;

        case WM_HOTKEY:
            if (wp == kHotkeyId) {
                toggle_manual_hide();
                return 0;
            }
            break;

        case WM_APP_FULLSCREEN_CHANGED:
            on_fullscreen_changed(wp != 0);
            return 0;

        case WM_EXITSIZEMOVE:
            on_drag_finished();
            return 0;

        case WM_DISPLAYCHANGE:
            on_display_change();
            return 0;

        case WM_APP_STATS_READY: {
            auto* payload = reinterpret_cast<Stats*>(lp);
            if (payload) {
                set_stats(*payload);
                // Stage H: only persist when the worker reports a real online
                // success. Offline-flag-only updates from WM_APP_STATS_FAILED
                // must not overwrite the cached value.
                if (cb_stats_persisted_ && payload->has_data && !payload->offline) {
                    cb_stats_persisted_(*payload);
                }
                delete payload;
            }
            return 0;
        }

        case WM_APP_STATS_FAILED: {
            auto* err = reinterpret_cast<std::wstring*>(lp);
            // Keep last_success_stats; just flip the offline bit on top.
            Stats next = stats_;
            next.offline = true;
            set_stats(next);
            if (err) delete err;
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) tracking_mouse_ = true;
            }
            if (!hover_) {
                hover_ = true;
                redraw();
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            tracking_mouse_ = false;
            if (hover_) {
                hover_ = false;
                redraw();
            }
            return 0;
        }

        case WM_DPICHANGED: {
            UINT new_dpi = HIWORD(wp);
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            on_dpi_changed(new_dpi, r ? *r : RECT{0,0,0,0});
            return 0;
        }

        case WM_DESTROY:
            UnregisterHotKey(hwnd, kHotkeyId);
            KillTimer(hwnd, kAnimTimerId);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void BallWindow::redraw() {
    if (!hwnd_) return;

    const int w = diameter_ + padding_ * 2;
    const int h = w;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;  // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) {
        ReleaseDC(nullptr, screen);
        return;
    }
    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ old = SelectObject(mem, dib);

    // Zero out so any pixel we don't touch is fully transparent (R=G=B=A=0).
    ZeroMemory(bits, static_cast<size_t>(w) * h * 4);

    const Level   lvl   = compute_level();
    const Rgb     color = pick_color(lvl);
    const float   cx    = static_cast<float>(w) * 0.5f;
    const float   cy    = static_cast<float>(h) * 0.5f;
    const float   r0    = static_cast<float>(diameter_) * 0.5f;

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);

        auto lighten = [](Rgb c, float f) {
            auto mix = [f](unsigned char v) {
                return static_cast<unsigned char>(v + (255 - v) * f);
            };
            return Rgb{mix(c.r), mix(c.g), mix(c.b)};
        };
        auto darken = [](Rgb c, float f) {
            auto mix = [f](unsigned char v) {
                return static_cast<unsigned char>(v * (1.0f - f));
            };
            return Rgb{mix(c.r), mix(c.g), mix(c.b)};
        };

        // ---- Soft drop shadow: 6 stacked rings, slightly biased downward for
        // an ambient + directional look. Each ring contributes a few alpha
        // points; the outermost is the most diffuse. Keeping the offset tiny
        // (1px) avoids a "floating above desk" look.
        const int   kShadowRings = 6;
        const float kShadowYBias = 1.0f;
        for (int i = kShadowRings; i >= 1; --i) {
            float bump  = 1.2f * static_cast<float>(i);
            BYTE  alpha = static_cast<BYTE>(6 + (kShadowRings - i) * 5);
            Gdiplus::SolidBrush sb(Gdiplus::Color(alpha, 0, 0, 0));
            g.FillEllipse(&sb,
                          cx - r0 - bump,
                          cy - r0 - bump + kShadowYBias,
                          (r0 + bump) * 2.0f,
                          (r0 + bump) * 2.0f);
        }

        // ---- Main ball fill: radial gradient for a glossy 3D sphere look.
        // PathGradientBrush lets us push the "lit" center up-left while the
        // surround points darken toward the edge, which reads as a sphere
        // under an off-axis light without needing shaders.
        const Rgb center_rgb = lighten(color, 0.35f);
        const Rgb edge_rgb   = darken(color,   0.22f);

        Gdiplus::GraphicsPath ball_path;
        ball_path.AddEllipse(cx - r0, cy - r0, r0 * 2.0f, r0 * 2.0f);

        Gdiplus::PathGradientBrush ball_pgb(&ball_path);
        ball_pgb.SetCenterPoint(
            Gdiplus::PointF(cx - r0 * 0.25f, cy - r0 * 0.28f));
        ball_pgb.SetCenterColor(
            Gdiplus::Color(kFillAlpha, center_rgb.r, center_rgb.g, center_rgb.b));
        Gdiplus::Color surround[] = {
            Gdiplus::Color(kFillAlpha, edge_rgb.r, edge_rgb.g, edge_rgb.b)
        };
        int surround_n = 1;
        ball_pgb.SetSurroundColors(surround, &surround_n);
        // A tight focus scale keeps the lit zone near the center instead of
        // washing the whole ball; the default would make the gradient too flat.
        ball_pgb.SetFocusScales(0.05f, 0.05f);
        g.FillPath(&ball_pgb, &ball_path);

        // ---- Subtle dark rim: anchors the sphere shape against dark desktops
        // and sharpens the silhouette. Kept thin (<1px stroke) so it doesn't
        // look cartoon-y.
        {
            Gdiplus::Pen rim(Gdiplus::Color(80, 0, 0, 0), 1.0f);
            g.DrawEllipse(&rim, cx - r0 + 0.5f, cy - r0 + 0.5f,
                          (r0 - 0.5f) * 2.0f, (r0 - 0.5f) * 2.0f);
        }

        // ---- Glossy top highlight: small elliptical hotspot, bright center
        // fading to transparent. This is what sells the "glass marble" feel.
        {
            const float hx  = cx - r0 * 0.22f;
            const float hy  = cy - r0 * 0.42f;
            const float hrx = r0 * 0.52f;
            const float hry = r0 * 0.30f;

            Gdiplus::GraphicsPath hi_path;
            hi_path.AddEllipse(hx - hrx, hy - hry, hrx * 2.0f, hry * 2.0f);

            Gdiplus::PathGradientBrush hi(&hi_path);
            hi.SetCenterPoint(Gdiplus::PointF(hx, hy - hry * 0.25f));
            hi.SetCenterColor(Gdiplus::Color(170, 255, 255, 255));
            Gdiplus::Color hi_surround[] = { Gdiplus::Color(0, 255, 255, 255) };
            int hi_n = 1;
            hi.SetSurroundColors(hi_surround, &hi_n);
            g.FillPath(&hi, &hi_path);
        }

        // ---- Offline red ring overlay (drawn on top of gray fill).
        if (lvl == Level::Offline) {
            Gdiplus::Pen pen(Gdiplus::Color(255, kRing.r, kRing.g, kRing.b), 2.0f);
            // Inset by 1px so the 2px stroke stays inside the antialiased edge.
            g.DrawEllipse(&pen, cx - r0 + 1.0f, cy - r0 + 1.0f,
                          (r0 - 1.0f) * 2.0f, (r0 - 1.0f) * 2.0f);
        }

        // ---- Text: primary line ($X.XX or total tokens) + optional
        // secondary line (↑input  ↓output). Two-line layout is skipped
        // when secondary is empty (first launch / zero-token day) so the
        // cost stays dead-center.
        Gdiplus::FontFamily yahei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily segoe(L"Segoe UI");
        const Gdiplus::FontFamily& ff =
            yahei.IsAvailable() ? yahei : segoe;

        const TextLines lines    = compose_lines();
        const float scale        = static_cast<float>(diameter_) / 96.0f;
        const float primary_pt   = 13.0f * scale;
        const float secondary_pt = 7.5f  * scale;

        Gdiplus::Font primary_font(&ff, primary_pt,
                                   Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
        Gdiplus::Font secondary_font(&ff, secondary_pt,
                                     Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

        Gdiplus::SolidBrush text_brush(Gdiplus::Color(255, 255, 255, 255));
        // Soft drop-shadow brush for the primary text so it stays legible on
        // the lighter top half of the gradient.
        Gdiplus::SolidBrush text_shadow(Gdiplus::Color(110, 0, 0, 0));
        Gdiplus::SolidBrush secondary_brush(Gdiplus::Color(225, 255, 255, 255));

        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sf.SetTrimming(Gdiplus::StringTrimmingNone);

        if (lines.secondary.empty()) {
            Gdiplus::RectF rect(cx - r0, cy - r0, r0 * 2.0f, r0 * 2.0f);
            Gdiplus::RectF shadow_rect(rect.X, rect.Y + 1.0f, rect.Width, rect.Height);
            g.DrawString(lines.primary.c_str(),
                         static_cast<INT>(lines.primary.size()),
                         &primary_font, shadow_rect, &sf, &text_shadow);
            g.DrawString(lines.primary.c_str(),
                         static_cast<INT>(lines.primary.size()),
                         &primary_font, rect, &sf, &text_brush);
        } else {
            // Primary occupies roughly the upper 60% of the ball, secondary
            // the lower 35%; a small gap between them lets both breathe.
            const float primary_h   = diameter_ * 0.50f;
            const float secondary_h = diameter_ * 0.28f;
            Gdiplus::RectF primary_rect(
                cx - r0, cy - primary_h * 0.55f, r0 * 2.0f, primary_h);
            Gdiplus::RectF secondary_rect(
                cx - r0, cy + primary_h * 0.08f, r0 * 2.0f, secondary_h);
            Gdiplus::RectF primary_shadow(
                primary_rect.X, primary_rect.Y + 1.0f,
                primary_rect.Width, primary_rect.Height);

            g.DrawString(lines.primary.c_str(),
                         static_cast<INT>(lines.primary.size()),
                         &primary_font, primary_shadow, &sf, &text_shadow);
            g.DrawString(lines.primary.c_str(),
                         static_cast<INT>(lines.primary.size()),
                         &primary_font, primary_rect, &sf, &text_brush);
            g.DrawString(lines.secondary.c_str(),
                         static_cast<INT>(lines.secondary.size()),
                         &secondary_font, secondary_rect, &sf, &secondary_brush);
        }
    }

    // Premultiply alpha. UpdateLayeredWindow with AC_SRC_ALPHA expects each
    // pixel's RGB to already be scaled by its alpha; without this, edges look
    // chalky and the dark fill bleeds white. Stage I: also fold the global
    // alpha_mul_ (fade-in/out) into both the alpha channel and the PMA RGB,
    // so the entire bitmap dims uniformly without a second compositing pass.
    auto* px = static_cast<unsigned char*>(bits);
    const size_t count = static_cast<size_t>(w) * h;
    const double mul = alpha_mul_ < 0.0 ? 0.0 : (alpha_mul_ > 1.0 ? 1.0 : alpha_mul_);
    for (size_t i = 0; i < count; ++i) {
        unsigned a = px[3];
        if (mul < 1.0) a = static_cast<unsigned>(a * mul + 0.5);
        if (a == 0) {
            px[0] = px[1] = px[2] = 0;
        } else if (a < 255) {
            px[0] = static_cast<unsigned char>((px[0] * a + 127) / 255);
            px[1] = static_cast<unsigned char>((px[1] * a + 127) / 255);
            px[2] = static_cast<unsigned char>((px[2] * a + 127) / 255);
        }
        px[3] = static_cast<unsigned char>(a);
        px += 4;
    }

    POINT src{0, 0};
    SIZE  size{w, h};
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat         = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, screen, nullptr, &size,
                        mem, &src, 0, &bf, ULW_ALPHA);

    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(dib);
    ReleaseDC(nullptr, screen);
}

// ===== Stage I: animation + DPI + monitor + visibility =====

void BallWindow::start_fade(double from, double to, int ms, AnimState end_state) {
    alpha_mul_        = from;
    anim_from_        = from;
    anim_to_          = to;
    anim_duration_ms_ = ms < 1 ? 1 : ms;
    anim_start_tick_  = GetTickCount();
    anim_state_       = end_state;
    // 16ms ~ 60fps; SetTimer is "good enough" for a one-shot UI flourish.
    SetTimer(hwnd_, kAnimTimerId, 16, nullptr);
    redraw();
}

void BallWindow::anim_tick() {
    DWORD now = GetTickCount();
    double t = static_cast<double>(now - anim_start_tick_) /
               static_cast<double>(anim_duration_ms_);
    bool done = false;
    if (t >= 1.0) { t = 1.0; done = true; }
    alpha_mul_ = anim_from_ + (anim_to_ - anim_from_) * t;
    redraw();
    if (!done) return;

    KillTimer(hwnd_, kAnimTimerId);
    AnimState end = anim_state_;
    anim_state_ = AnimState::Idle;
    switch (end) {
        case AnimState::FadeOutThenHide:
            ShowWindow(hwnd_, SW_HIDE);
            break;
        case AnimState::FadeOutThenDestroy:
            DestroyWindow(hwnd_);
            break;
        default:
            break;  // FadeIn / FadeOut / Idle: nothing more to do
    }
}

void BallWindow::start_fade_in() {
    start_fade(alpha_mul_, 1.0, 250, AnimState::FadeIn);
}

void BallWindow::start_fade_out_and_hide() {
    start_fade(alpha_mul_, 0.0, 150, AnimState::FadeOutThenHide);
}

void BallWindow::start_fade_out_and_destroy() {
    start_fade(alpha_mul_, 0.0, 200, AnimState::FadeOutThenDestroy);
}

void BallWindow::show_with_fade_in() {
    if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    start_fade(0.0, 1.0, 250, AnimState::FadeIn);
}

void BallWindow::on_fullscreen_changed(bool active) {
    // Don't undo a manual hide; the user explicitly asked for invisibility.
    if (manual_hidden_) return;
    if (active) {
        if (!fs_hidden_) {
            fs_hidden_ = true;
            start_fade_out_and_hide();
        }
    } else {
        if (fs_hidden_) {
            fs_hidden_ = false;
            show_with_fade_in();
        }
    }
}

void BallWindow::toggle_manual_hide() {
    if (manual_hidden_) {
        manual_hidden_ = false;
        // If a fullscreen app is on top right now, stay hidden; the next
        // foreground change will restore us.
        if (!fs_hidden_) show_with_fade_in();
    } else {
        manual_hidden_ = true;
        start_fade_out_and_hide();
    }
}

void BallWindow::on_dpi_changed(UINT new_dpi, const RECT& suggested) {
    recompute_metrics_for_dpi(new_dpi);
    // Honour the suggested rect (DWM aligns it to the new monitor) but
    // override the size with our DPI-scaled total. Center on the suggested
    // rect's centroid so the apparent ball position is preserved across the
    // resize delta.
    int new_total = diameter_ + padding_ * 2;
    int cx = (suggested.left + suggested.right) / 2;
    int cy = (suggested.top  + suggested.bottom) / 2;
    SetWindowPos(hwnd_, nullptr,
                 cx - new_total / 2, cy - new_total / 2,
                 new_total, new_total,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    redraw();
}

void BallWindow::on_drag_finished() {
    monitor_state_.remember_current(hwnd_);
    // Stage H: forward to gui_main so it can flush config.json. Done after
    // remember_current so the snapshot the callback will read is current.
    if (cb_drag_persist_) cb_drag_persist_();
}

void BallWindow::on_display_change() {
    monitor_state_.reconcile(hwnd_);
}

}  // namespace tokenball
