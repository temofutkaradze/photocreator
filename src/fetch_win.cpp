// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fetch_win.hpp"

#include <windows.h>
#include <winhttp.h>

#include <memory>

namespace pc {
namespace {
struct CloseHandleHttp {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseHandleHttp>;
}  // namespace

bool https_get(const std::string& url, std::vector<std::uint8_t>& out, std::string& error,
               const std::atomic<bool>& cancelled) {
    const std::wstring wide(url.begin(), url.end());  // our URLs are ASCII
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256] = {}, path[2048] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    const auto fail = [&](const char* step) {
        error = std::string(step) + ", Windows error " + std::to_string(GetLastError());
        return false;
    };
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return fail("bad address");
    Handle session(WinHttpOpen(L"PhotoCreator", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return fail("cannot start");
    WinHttpSetTimeouts(session.get(), 15000, 15000, 30000, 30000);
    Handle connection(WinHttpConnect(session.get(), host, parts.nPort, 0));
    if (!connection) return fail("cannot connect");
    Handle request(WinHttpOpenRequest(connection.get(), L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) return fail("cannot request");
    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr))
        return fail("no response");
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200) {
        error = "server answered " + std::to_string(status);
        return false;
    }
    std::uint8_t buffer[64 * 1024];
    for (;;) {
        if (cancelled) {
            error = "cancelled";
            return false;
        }
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), buffer, sizeof(buffer), &read)) return fail("download interrupted");
        if (!read) return true;
        out.insert(out.end(), buffer, buffer + read);
    }
}
}  // namespace pc
