// HttpClient.cpp - WinHTTP GET. Pure Win32, no abstraction layer.
#include "HttpClient.h"

#include <windows.h>
#include <winhttp.h>

#include <stdexcept>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace tokenball {

namespace {

// RAII for HINTERNET so we don't leak on the half-dozen early returns / throws.
struct HInternetGuard {
    HINTERNET h = nullptr;
    HInternetGuard() = default;
    explicit HInternetGuard(HINTERNET handle) : h(handle) {}
    ~HInternetGuard() { if (h) WinHttpCloseHandle(h); }
    HInternetGuard(const HInternetGuard&) = delete;
    HInternetGuard& operator=(const HInternetGuard&) = delete;
    HINTERNET release() { HINTERNET t = h; h = nullptr; return t; }
    operator HINTERNET() const { return h; }
};

[[noreturn]] void throw_winhttp(const char* stage) {
    DWORD gle = GetLastError();
    throw std::runtime_error(
        std::string("winhttp: ") + stage + " failed, gle=" + std::to_string(gle));
}

DWORD clamp_to_dword(std::chrono::milliseconds ms) {
    auto count = ms.count();
    if (count < 0) return 0;
    if (count > static_cast<long long>(0x7FFFFFFF)) return 0x7FFFFFFF;
    return static_cast<DWORD>(count);
}

}  // namespace

HttpClient::HttpClient() = default;
HttpClient::~HttpClient() = default;

HttpResponse HttpClient::get(const std::wstring& url,
                             std::chrono::milliseconds connect_timeout,
                             std::chrono::milliseconds read_timeout) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    uc.lpszHostName     = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath      = path; uc.dwUrlPathLength  = 2048;
    // scheme/port read via uc.nScheme / uc.nPort (no buffer needed)

    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        throw_winhttp("WinHttpCrackUrl");
    }

    HInternetGuard session(WinHttpOpen(
        L"TokenBall/0.1",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session.h) throw_winhttp("WinHttpOpen");

    DWORD ct = clamp_to_dword(connect_timeout);
    DWORD rt = clamp_to_dword(read_timeout);
    // resolve / connect / send / receive
    if (!WinHttpSetTimeouts(session.h, static_cast<int>(ct), static_cast<int>(ct),
                            static_cast<int>(ct), static_cast<int>(rt))) {
        throw_winhttp("WinHttpSetTimeouts");
    }

    HInternetGuard conn(WinHttpConnect(session.h, host, uc.nPort, 0));
    if (!conn.h) throw_winhttp("WinHttpConnect");

    const bool secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    HInternetGuard req(WinHttpOpenRequest(
        conn.h,
        L"GET",
        path,
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        secure ? WINHTTP_FLAG_SECURE : 0));
    if (!req.h) throw_winhttp("WinHttpOpenRequest");

    if (!WinHttpSendRequest(req.h,
                            WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0,
                            0, 0)) {
        throw_winhttp("WinHttpSendRequest");
    }

    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        throw_winhttp("WinHttpReceiveResponse");
    }

    HttpResponse resp;

    DWORD status = 0;
    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &status_size,
                             WINHTTP_NO_HEADER_INDEX)) {
        throw_winhttp("WinHttpQueryHeaders");
    }
    resp.status = static_cast<long>(status);

    // Drain body. WinHttpQueryDataAvailable returns 0 avail at EOF.
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail)) {
            throw_winhttp("WinHttpQueryDataAvailable");
        }
        if (avail == 0) break;

        std::vector<char> buf(avail);
        DWORD read = 0;
        if (!WinHttpReadData(req.h, buf.data(), avail, &read)) {
            throw_winhttp("WinHttpReadData");
        }
        if (read == 0) break;
        resp.body.append(buf.data(), read);
    }

    return resp;
}

}  // namespace tokenball
