// BallWindowDComp.cpp - DirectComposition pipeline skeleton.
//
// Reference: microsoft/Windows-classic-samples/Samples/DirectComposition.
// This compiles when CMake option TOKENBALL_USE_DCOMP=ON. Runtime correctness
// (visual on screen, premultiplied alpha edges, DPI scaling) is to be confirmed
// on a Windows host in a later stage.

#include "BallWindowDComp.h"

#include <d2d1.h>
#include <cwchar>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dcomp.lib")

using Microsoft::WRL::ComPtr;

namespace tokenball {

constexpr wchar_t BallWindowDComp::kClassName[];

BallWindowDComp::BallWindowDComp(HINSTANCE hInst) : hinst_(hInst) {}

BallWindowDComp::~BallWindowDComp() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool BallWindowDComp::create(int x, int y, int diameter) {
    diameter_ = diameter;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &BallWindowDComp::static_wnd_proc;
    wc.hInstance     = hinst_;
    wc.hCursor       = LoadCursor(nullptr, IDC_HAND);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) {
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) return false;
    }

    // WS_EX_NOREDIRECTIONBITMAP is mandatory for DComp: it tells DWM to skip
    // creating a redirection surface so the swap chain composes directly.
    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        kClassName, L"TokenBall",
        WS_POPUP,
        x, y, diameter_, diameter_,
        nullptr, nullptr, hinst_, this);

    if (!hwnd_) return false;

    if (!init_render()) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    render();
    return true;
}

void BallWindowDComp::set_stats(const Stats& s) {
    // TODO: phase F D2D pipeline -- mirror BallWindow's color-tier / hover /
    // offline / shadow logic. For now we only store and re-render the
    // placeholder so the swap is wire-compatible with the GDI+ path.
    stats_ = s;
    if (hwnd_) render();
}

BallWindowDComp::Level BallWindowDComp::current_level() const {
    return compute_ball_level(stats_.cost_usd, stats_.offline, stats_.has_data);
}

LRESULT CALLBACK BallWindowDComp::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    BallWindowDComp* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<BallWindowDComp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<BallWindowDComp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->wnd_proc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT BallWindowDComp::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST:
            return HTCAPTION;

        case WM_PAINT:
            render();
            ValidateRect(hwnd, nullptr);
            return 0;

        case WM_DPICHANGED: {
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            if (r) {
                SetWindowPos(hwnd, nullptr, r->left, r->top,
                             r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool BallWindowDComp::init_render() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION,
        d3d_device_.GetAddressOf(), nullptr, nullptr);
    if (FAILED(hr)) return false;

    ComPtr<IDXGIDevice> dxgi_device;
    hr = d3d_device_.As(&dxgi_device);
    if (FAILED(hr)) return false;

    ComPtr<IDXGIFactory2> factory;
    hr = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width            = static_cast<UINT>(diameter_);
    desc.Height           = static_cast<UINT>(diameter_);
    desc.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount      = 2;
    desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode        = DXGI_ALPHA_MODE_PREMULTIPLIED;
    hr = factory->CreateSwapChainForComposition(
        dxgi_device.Get(), &desc, nullptr, swap_chain_.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                           IID_PPV_ARGS(d2d_factory_.GetAddressOf()));
    if (FAILED(hr)) return false;

    hr = d2d_factory_->CreateDevice(dxgi_device.Get(), d2d_device_.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = d2d_device_->CreateDeviceContext(
        D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d_ctx_.GetAddressOf());
    if (FAILED(hr)) return false;

    ComPtr<IDXGISurface2> back_surface;
    hr = swap_chain_->GetBuffer(0, IID_PPV_ARGS(back_surface.GetAddressOf()));
    if (FAILED(hr)) return false;

    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    hr = d2d_ctx_->CreateBitmapFromDxgiSurface(
        back_surface.Get(), &bp, d2d_target_.GetAddressOf());
    if (FAILED(hr)) return false;

    d2d_ctx_->SetTarget(d2d_target_.Get());

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf()));
    if (FAILED(hr)) return false;

    hr = dwrite_factory_->CreateTextFormat(
        L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        diameter_ * 0.22f, L"en-us", text_format_.GetAddressOf());
    if (FAILED(hr)) return false;
    text_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    text_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    hr = DCompositionCreateDevice(
        dxgi_device.Get(), IID_PPV_ARGS(dcomp_device_.GetAddressOf()));
    if (FAILED(hr)) return false;

    hr = dcomp_device_->CreateTargetForHwnd(
        hwnd_, TRUE, dcomp_target_.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = dcomp_device_->CreateVisual(dcomp_visual_.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = dcomp_visual_->SetContent(swap_chain_.Get());
    if (FAILED(hr)) return false;

    hr = dcomp_target_->SetRoot(dcomp_visual_.Get());
    if (FAILED(hr)) return false;

    hr = dcomp_device_->Commit();
    return SUCCEEDED(hr);
}

void BallWindowDComp::render() {
    if (!d2d_ctx_ || !swap_chain_) return;

    d2d_ctx_->BeginDraw();
    d2d_ctx_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const float r = diameter_ * 0.5f;
    D2D1_ELLIPSE ellipse = D2D1::Ellipse(D2D1::Point2F(r, r), r - 0.5f, r - 0.5f);

    // Premultiplied: (R*A, G*A, B*A, A). 30/255 ~ 0.118; 180/255 ~ 0.706.
    const float a = 0.706f;
    const float c = 30.0f / 255.0f * a;
    ComPtr<ID2D1SolidColorBrush> fill;
    d2d_ctx_->CreateSolidColorBrush(D2D1::ColorF(c, c, c, a), fill.GetAddressOf());
    d2d_ctx_->FillEllipse(&ellipse, fill.Get());

    ComPtr<ID2D1SolidColorBrush> text_brush;
    d2d_ctx_->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), text_brush.GetAddressOf());

    // TODO: phase F D2D pipeline -- format from stats_ (color tier + hover
    // toggle + offline overlay). Stage E placeholder kept until the GDI+
    // baseline is signed off on a Windows host.
    D2D1_RECT_F rect = D2D1::RectF(
        0.0f, 0.0f,
        static_cast<float>(diameter_), static_cast<float>(diameter_));
    const wchar_t* placeholder = stats_.has_data ? L"$0.00" : L"--";
    UINT32 placeholder_len = static_cast<UINT32>(std::wcslen(placeholder));
    d2d_ctx_->DrawText(
        placeholder, placeholder_len,
        text_format_.Get(), rect, text_brush.Get());

    d2d_ctx_->EndDraw();
    swap_chain_->Present(1, 0);
    if (dcomp_device_) dcomp_device_->Commit();
}

}  // namespace tokenball
