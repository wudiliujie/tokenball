// BallWindowDComp.h - DirectComposition + D2D + DirectWrite pipeline.
// Optional, gated by CMake option TOKENBALL_USE_DCOMP. Mirrors BallWindow's
// public surface so gui_main.cpp can swap implementations later via typedef.
//
// Stage F: interface signatures synced with BallWindow (Stats / Level /
// set_stats / current_level). The render body still draws the stage-E
// placeholder; visual parity with the GDI+ path is a later pass.
//
// Reference: microsoft/Windows-classic-samples/Samples/DirectComposition.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <wrl/client.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>

#include <cstdint>
#include <string>

#include "BallLogic.h"

namespace tokenball {

class BallWindowDComp {
public:
    using Level = BallLevel;

    struct Stats {
        double   cost_usd      = 0.0;
        uint64_t total_tokens  = 0;
        uint64_t input_tokens  = 0;
        uint64_t output_tokens = 0;
        bool     offline       = false;
        bool     has_data      = false;
    };

    explicit BallWindowDComp(HINSTANCE hInst);
    ~BallWindowDComp();

    BallWindowDComp(const BallWindowDComp&) = delete;
    BallWindowDComp& operator=(const BallWindowDComp&) = delete;

    bool create(int x, int y, int diameter = 96);
    HWND hwnd() const { return hwnd_; }

    // Must be called on the UI thread; same contract as BallWindow::set_stats.
    void set_stats(const Stats& s);
    Level current_level() const;

private:
    static LRESULT CALLBACK static_wnd_proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT wnd_proc(HWND, UINT, WPARAM, LPARAM);

    bool init_render();
    void render();

    HINSTANCE hinst_ = nullptr;
    HWND      hwnd_  = nullptr;
    int       diameter_ = 96;
    Stats     stats_{};
    bool      hover_   = false;

    Microsoft::WRL::ComPtr<ID3D11Device>          d3d_device_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1>       swap_chain_;
    Microsoft::WRL::ComPtr<ID2D1Factory1>         d2d_factory_;
    Microsoft::WRL::ComPtr<ID2D1Device>           d2d_device_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext>    d2d_ctx_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1>          d2d_target_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwrite_factory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     text_format_;
    Microsoft::WRL::ComPtr<IDCompositionDevice>   dcomp_device_;
    Microsoft::WRL::ComPtr<IDCompositionTarget>   dcomp_target_;
    Microsoft::WRL::ComPtr<IDCompositionVisual>   dcomp_visual_;

    static constexpr wchar_t kClassName[] = L"TokenBallWindowDComp";
};

}  // namespace tokenball
