// Autostart.cpp - HKCU\...\Run helpers. Errors are swallowed into bool.
// HKCU (not HKLM) so we never need elevation; matches design doc 5.7.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "Autostart.h"

#include <windows.h>

#include <string>

#pragma comment(lib, "advapi32.lib")

namespace tokenball::autostart {

namespace {

constexpr wchar_t kRunKey[]  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"TokenBall";

std::wstring exe_path() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::wstring();
    // Quote the path so spaces in "C:\Program Files\..." don't break Run parsing.
    std::wstring quoted;
    quoted.reserve(n + 2);
    quoted.push_back(L'"');
    quoted.append(buf, n);
    quoted.push_back(L'"');
    return quoted;
}

}  // namespace

bool set(bool enable) {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) return false;

    bool ok = false;
    if (enable) {
        std::wstring path = exe_path();
        if (!path.empty()) {
            const DWORD cb = static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t));
            rc = RegSetValueExW(key, kValueName, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(path.c_str()), cb);
            ok = (rc == ERROR_SUCCESS);
        }
    } else {
        rc = RegDeleteValueW(key, kValueName);
        // Treat "value already absent" as success so toggling is idempotent.
        ok = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(key);
    return ok;
}

bool is_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb   = 0;
    LONG rc = RegQueryValueExW(key, kValueName, nullptr, &type, nullptr, &cb);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && type == REG_SZ && cb > 0;
}

}  // namespace tokenball::autostart
