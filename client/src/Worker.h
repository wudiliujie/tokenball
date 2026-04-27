// Worker.h - Background HTTP fetch thread with exponential backoff.
//
// Lifecycle:
//   FetchWorker fw(hwnd, WM_APP_STATS_READY, WM_APP_STATS_FAILED);
//   fw.set_url(L"http://host:8787/api/usage/today");
//   fw.start();
//   fw.trigger();      // poke from UI thread (e.g. WM_TIMER, menu "refresh")
//   ...
//   fw.stop();         // signal quit + join (call from WM_DESTROY)
//
// Thread model:
//   One std::thread waits on (g_quit, g_trigger). On trigger it runs the
//   retry loop (delays 0/1/2/4 s). Success -> PostMessage(msg_ready,
//   new BallWindow::Stats{...}). Final failure -> PostMessage(msg_failed,
//   new std::wstring{error}). The wndproc owns and deletes the payload.
//
//   set_url is mutex-guarded; trigger is just SetEvent. Empty url -> the
//   worker no-ops the round and posts a single failure with "no url".
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace tokenball {

class FetchWorker {
public:
    FetchWorker(HWND ui_hwnd, UINT msg_ready, UINT msg_failed);
    ~FetchWorker();

    FetchWorker(const FetchWorker&) = delete;
    FetchWorker& operator=(const FetchWorker&) = delete;

    void start();
    void stop();

    void set_url(std::wstring url);
    void trigger();

private:
    void run();
    // Wait for `ms` while still bailing within ~1s of a quit signal.
    // Returns true if the quit event fired (caller should exit).
    bool wait_with_quit_check(int ms);
    // Single attempt round (no retries inside). Throws on any failure.
    void do_one_fetch(const std::wstring& url);

    HWND        ui_hwnd_;
    UINT        msg_ready_;
    UINT        msg_failed_;

    HANDLE      ev_trigger_ = nullptr;
    HANDLE      ev_quit_    = nullptr;

    std::mutex   url_mtx_;
    std::wstring url_;

    std::thread  thread_;
    std::atomic<bool> running_{false};
};

}  // namespace tokenball
