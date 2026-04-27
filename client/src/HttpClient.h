// HttpClient.h - Thin synchronous WinHTTP GET wrapper.
// Windows-only. No retries, no async; that belongs to a higher layer.
#pragma once

#include <chrono>
#include <string>

namespace tokenball {

struct HttpResponse {
    long status = 0;
    std::string body;
};

class HttpClient {
public:
    HttpClient();
    ~HttpClient();

    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    // Throws std::runtime_error on any WinHTTP failure with stage + GetLastError.
    // Does not interpret status code (caller decides what counts as success).
    HttpResponse get(const std::wstring& url,
                     std::chrono::milliseconds connect_timeout = std::chrono::seconds(3),
                     std::chrono::milliseconds read_timeout    = std::chrono::seconds(5));
};

}  // namespace tokenball
