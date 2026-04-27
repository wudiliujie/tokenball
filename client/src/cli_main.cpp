// cli_main.cpp - tokenball_cli: smoke-test the data layer end to end.
// Usage: tokenball_cli <url>
#include "Dto.h"
#include "HttpClient.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

namespace {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        w.data(), n);
    return w;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: tokenball_cli <url>\n");
        return 1;
    }

    // Console output as UTF-8 so non-ASCII model names render correctly.
    SetConsoleOutputCP(CP_UTF8);

    try {
        const std::wstring url = utf8_to_wide(argv[1]);

        tokenball::HttpClient client;
        auto resp = client.get(url);
        std::printf("status=%ld\n", resp.status);

        if (resp.status != 200) {
            std::fprintf(stderr, "non-200 response, body:\n%s\n", resp.body.c_str());
            return 1;
        }

        auto stats = tokenball::parse_daily_usage(resp.body);
        std::printf("date=%s\n",            stats.date.c_str());
        std::printf("total_tokens=%llu\n",  static_cast<unsigned long long>(stats.total_tokens));
        std::printf("total_cost_usd=%.4f\n", stats.total_cost_usd);
        std::printf("updated_at=%s\n",      stats.updated_at.c_str());

        std::printf("%-30s | %11s | %11s | %11s | %11s | %11s\n",
                    "model", "input", "output", "cache_r", "cache_c", "cost_usd");
        for (const auto& [name, m] : stats.by_model) {
            std::printf("%-30s | %11llu | %11llu | %11llu | %11llu | %11.4f\n",
                        name.c_str(),
                        static_cast<unsigned long long>(m.counts.input),
                        static_cast<unsigned long long>(m.counts.output),
                        static_cast<unsigned long long>(m.counts.cache_read),
                        static_cast<unsigned long long>(m.counts.cache_creation),
                        m.cost_usd);
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
