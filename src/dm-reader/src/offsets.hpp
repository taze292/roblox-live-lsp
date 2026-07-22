// offsets.hpp — runtime offset table, populated from imtheo.lol at startup
// Uses nlohmann/json for robust parsing.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <json.hpp>   // nlohmann/json single-header

// Flat offset store: category -> { field -> value }
using OffsetMap = std::unordered_map<std::string, std::unordered_map<std::string, std::uintptr_t>>;

// Populated once by fetch_offsets(); everything else reads from here.
inline OffsetMap g_offsets;

inline std::uintptr_t offset(const std::string& category, const std::string& field) {
    auto cat = g_offsets.find(category);
    if (cat == g_offsets.end())
        throw std::runtime_error("Offset category not found: " + category);
    auto fld = cat->second.find(field);
    if (fld == cat->second.end())
        throw std::runtime_error("Offset field not found: " + category + "." + field);
    return fld->second;
}

// ---------------------------------------------------------------------------
// HTTP fetch (WinINet — no extra deps)
// ---------------------------------------------------------------------------
#include <wininet.h>
#pragma comment(lib, "wininet.lib")

namespace detail {

inline std::string wininet_get(const std::wstring& host, const std::wstring& path) {
    HINTERNET session = InternetOpenW(L"dm-reader/1.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!session) throw std::runtime_error("InternetOpen failed");

    HINTERNET conn = InternetConnectW(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT,
                                      nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0);
    if (!conn) { InternetCloseHandle(session); throw std::runtime_error("InternetConnect failed"); }

    HINTERNET req = HttpOpenRequestW(conn, L"GET", path.c_str(), nullptr, nullptr, nullptr,
                                     INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (!req) { InternetCloseHandle(conn); InternetCloseHandle(session); throw std::runtime_error("HttpOpenRequest failed"); }

    HttpSendRequestW(req, nullptr, 0, nullptr, 0);

    std::string body;
    char buf[4096];
    DWORD nread = 0;
    while (InternetReadFile(req, buf, sizeof(buf), &nread) && nread)
        body.append(buf, nread);

    InternetCloseHandle(req);
    InternetCloseHandle(conn);
    InternetCloseHandle(session);
    return body;
}

} // namespace detail

// Call once at startup. Throws on network failure or parse error.
inline void fetch_offsets() {
    std::string body = detail::wininet_get(L"offsets.imtheo.lol", L"/Offsets.json");

    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(body);
    } catch (const nlohmann::json::parse_error& e) {
        throw std::runtime_error(std::string("Offset JSON parse error: ") + e.what());
    }

    auto it = doc.find("Offsets");
    if (it == doc.end() || !it->is_object())
        throw std::runtime_error("Offset fetch returned no 'Offsets' key");

    for (auto& [cat, fields] : it->items()) {
        if (!fields.is_object()) continue;
        for (auto& [field, val] : fields.items()) {
            if (val.is_number_integer()) {
                g_offsets[cat][field] = static_cast<std::uintptr_t>(val.get<std::int64_t>());
            }
        }
    }

    if (g_offsets.empty())
        throw std::runtime_error("Offset fetch returned empty — check imtheo.lol response format");
}
