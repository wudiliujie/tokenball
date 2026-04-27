// Worker.cpp - implementation. See Worker.h for thread/lifecycle contract.

#include "Worker.h"

#include "BallWindow.h"
#include "Dto.h"
#include "HttpClient.h"
#include "RetrySchedule.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace tokenball {

namespace {

// Convert ASCII/UTF-8 std::string error message to wstring for PostMessage payload.
std::wstring widen(const std::string& s) {
    return std::wstring(s.begin(), s.end());
}

}  // namespace

FetchWorker::FetchWorker(HWND ui_hwnd, UINT msg_ready, UINT msg_failed)
    : ui_hwnd_(ui_hwnd), msg_ready_(msg_ready), msg_failed_(msg_failed) {
    // Auto-reset events: each SetEvent unblocks exactly one Wait, then re-arms.
    ev_trigger_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ev_quit_    = CreateEventW(nullptr, TRUE,  FALSE, nullptr);  // manual-reset for broadcast quit
}

FetchWorker::~FetchWorker() {
    stop();
    if (ev_trigger_) CloseHandle(ev_trigger_);
    if (ev_quit_)    CloseHandle(ev_quit_);
}

void FetchWorker::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread([this] { run(); });
}

void FetchWorker::stop() {
    if (!running_.exchange(false)) return;
    if (ev_quit_) SetEvent(ev_quit_);
    if (thread_.joinable()) {
        // Bounded join so a misbehaving WinHTTP call can't hang shutdown forever.
        // 5s is well past the 3+5s connect/read timeouts of HttpClient::get.
        // Wait BEFORE detach: native_handle() is invalidated by join/detach.
        HANDLE h = thread_.native_handle();
        DWORD wait_rc = WaitForSingleObject(h, 5000);
        if (wait_rc == WAIT_OBJECT_0) {
            thread_.join();
        } else {
            // Should never trigger in practice; documented as last-resort.
            TerminateThread(h, 0);
            thread_.detach();
        }
    }
}

void FetchWorker::set_url(std::wstring url) {
    std::lock_guard<std::mutex> lk(url_mtx_);
    url_ = std::move(url);
}

void FetchWorker::trigger() {
    if (ev_trigger_) SetEvent(ev_trigger_);
}

bool FetchWorker::wait_with_quit_check(int ms) {
    // Poll quit every <=1000ms so an exit signal during 4s backoff still bails fast.
    int remaining = ms;
    while (remaining > 0) {
        DWORD slice = static_cast<DWORD>(std::min(remaining, 1000));
        DWORD rc = WaitForSingleObject(ev_quit_, slice);
        if (rc == WAIT_OBJECT_0) return true;
        remaining -= static_cast<int>(slice);
    }
    return WaitForSingleObject(ev_quit_, 0) == WAIT_OBJECT_0;
}

void FetchWorker::do_one_fetch(const std::wstring& url) {
    HttpClient http;
    auto resp = http.get(url);
    if (resp.status != 200) {
        throw std::runtime_error("http status " + std::to_string(resp.status));
    }
    DailyUsage du = parse_daily_usage(resp.body);

    // Aggregate input/output across all models. We match the server panel's
    // Input column (pure prompt input — NOT cache_read/cache_creation, which
    // have their own panel columns). input + output therefore won't sum to
    // total_tokens; that's intentional since the ball is surfacing the
    // user-actionable figures, not a full ledger.
    uint64_t in_sum  = 0;
    uint64_t out_sum = 0;
    for (const auto& [_, m] : du.by_model) {
        in_sum  += m.counts.input;
        out_sum += m.counts.output;
    }

    auto* payload = new BallWindow::Stats{};
    payload->cost_usd      = du.total_cost_usd;
    payload->total_tokens  = du.total_tokens;
    payload->input_tokens  = in_sum;
    payload->output_tokens = out_sum;
    payload->offline       = false;
    payload->has_data      = true;
    if (!PostMessageW(ui_hwnd_, msg_ready_, 0, reinterpret_cast<LPARAM>(payload))) {
        // PostMessage failed (window gone?) -> reclaim, otherwise leak.
        delete payload;
    }
}

void FetchWorker::run() {
    HANDLE waits[2] = { ev_quit_, ev_trigger_ };
    for (;;) {
        DWORD rc = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (rc == WAIT_OBJECT_0) return;       // quit
        if (rc != WAIT_OBJECT_0 + 1) return;   // unexpected

        // Snapshot URL so a concurrent set_url() can't mutate mid-fetch.
        std::wstring url;
        {
            std::lock_guard<std::mutex> lk(url_mtx_);
            url = url_;
        }
        if (url.empty()) {
            auto* msg = new std::wstring(L"server URL not configured");
            if (!PostMessageW(ui_hwnd_, msg_failed_, 0, reinterpret_cast<LPARAM>(msg))) {
                delete msg;
            }
            continue;
        }

        std::wstring last_error;
        bool         success = false;
        for (int attempt = 0; attempt < kMaxFetchAttempts; ++attempt) {
            int delay = retry_delay_ms(attempt);
            if (delay > 0 && wait_with_quit_check(delay)) return;

            try {
                do_one_fetch(url);
                success = true;
                break;
            } catch (const std::exception& e) {
                last_error = widen(e.what());
            }
        }
        if (!success) {
            auto* msg = new std::wstring(last_error.empty() ? L"unknown error" : last_error);
            if (!PostMessageW(ui_hwnd_, msg_failed_, 0, reinterpret_cast<LPARAM>(msg))) {
                delete msg;
            }
        }
    }
}

}  // namespace tokenball
