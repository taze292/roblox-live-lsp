// offsets.hpp — runtime offset table, populated from imtheo.lol at startup
// Uses nlohmann/json for robust parsing.
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

#if __has_include(<nlohmann/json.hpp>)
#include <nlohmann/json.hpp>
#else
#include "json.hpp"
#endif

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
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN  // Prevent windows.h from pulling in winsock.h
#endif
#include <windows.h>
#include <wininet.h>
#include <iostream>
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

    if (!HttpSendRequestW(req, nullptr, 0, nullptr, 0)) {
        InternetCloseHandle(req);
        InternetCloseHandle(conn);
        InternetCloseHandle(session);
        throw std::runtime_error("HttpSendRequest failed");
    }

    DWORD statusCode = 0;
    DWORD statusCodeSize = sizeof(statusCode);
    if (HttpQueryInfoW(req, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeSize, nullptr)) {
        if (statusCode != 200) {
            InternetCloseHandle(req);
            InternetCloseHandle(conn);
            InternetCloseHandle(session);
            throw std::runtime_error("HTTP status code: " + std::to_string(statusCode));
        }
    }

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

inline bool g_quiet = false;

inline std::filesystem::path get_version_cache_path() {
    wchar_t tempPath[MAX_PATH];
    GetTempPathW(MAX_PATH, tempPath);
    return std::filesystem::path(tempPath) / "roblox_version_cache.json";
}

inline std::string get_cached_version(const std::string& exeHash) {
    if (exeHash.empty()) return {};
    auto p = get_version_cache_path();
    if (!std::filesystem::exists(p)) return {};
    try {
        std::ifstream f(p);
        nlohmann::json cacheJson = nlohmann::json::parse(f);
        if (cacheJson.contains(exeHash) && cacheJson[exeHash].is_string()) {
            return cacheJson[exeHash].get<std::string>();
        }
    } catch (...) {}
    return {};
}

inline void save_cached_version(const std::string& exeHash, const std::string& versionHash) {
    if (exeHash.empty() || versionHash.empty()) return;
    auto p = get_version_cache_path();
    nlohmann::json cacheJson = nlohmann::json::object();
    if (std::filesystem::exists(p)) {
        try {
            std::ifstream f(p);
            cacheJson = nlohmann::json::parse(f);
        } catch (...) {}
    }
    cacheJson[exeHash] = versionHash;
    try {
        std::ofstream f(p);
        f << cacheJson.dump(2);
    } catch (...) {}
}

// Call to populate offset table. Tries version-specific URL first if versionHash provided, otherwise falls back to LIVE.
// Returns true if version-specific offsets were loaded, false if fell back to LIVE.
inline bool fetch_offsets(const std::string& versionHash = "") {
    std::string body;
    bool loadedVersionSpecific = false;

    if (!versionHash.empty()) {
        std::vector<std::string> candidatePaths = {
            "/" + versionHash + "/offsets.json",
            "/" + versionHash + "/Offsets.json"
        };
        for (const auto& pathStr : candidatePaths) {
            std::wstring wpath(pathStr.begin(), pathStr.end());
            try {
                if (!g_quiet) std::cerr << "[dm-reader] Fetching version-specific offsets from: https://offsets.imtheo.lol" << pathStr << "\n" << std::flush;
                body = detail::wininet_get(L"offsets.imtheo.lol", wpath);
                loadedVersionSpecific = true;
                if (!g_quiet) std::cerr << "[dm-reader] Successfully loaded version-specific offsets for " << versionHash << "\n" << std::flush;
                break;
            } catch (const std::exception& e) {
                if (!g_quiet) std::cerr << "[dm-reader] Failed to fetch " << pathStr << ": " << e.what() << "\n" << std::flush;
            }
        }
    }

    if (!loadedVersionSpecific) {
        if (!versionHash.empty()) {
            std::cerr << "[dm-reader] WARNING: Roblox version '" << versionHash 
                      << "' has no offsets available. You may be on a non-LIVE channel build.\n"
                      << "[dm-reader] Only the LIVE channel is supported. "
                      << "Please switch to the default Roblox channel.\n" << std::flush;
        }

        if (!g_quiet) std::cerr << "[dm-reader] Fetching latest LIVE offsets from: https://offsets.imtheo.lol/Offsets.json\n" << std::flush;
        try {
            body = detail::wininet_get(L"offsets.imtheo.lol", L"/Offsets.json");
        } catch (...) {
            body = detail::wininet_get(L"offsets.imtheo.lol", L"/offsets.json");
        }
    }

    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(body);
    } catch (const nlohmann::json::parse_error& e) {
        throw std::runtime_error(std::string("Offset JSON parse error: ") + e.what());
    }

    const nlohmann::json* offsetsObj = nullptr;
    if (doc.contains("Offsets") && doc["Offsets"].is_object()) {
        offsetsObj = &doc["Offsets"];
    } else if (doc.is_object()) {
        offsetsObj = &doc;
    } else {
        throw std::runtime_error("Offset fetch returned invalid JSON structure");
    }

    g_offsets.clear();
    for (auto& [cat, fields] : offsetsObj->items()) {
        if (!fields.is_object()) continue;
        for (auto& [field, val] : fields.items()) {
            if (val.is_number_integer()) {
                g_offsets[cat][field] = static_cast<std::uintptr_t>(val.get<std::int64_t>());
            }
        }
    }

    if (g_offsets.empty())
        throw std::runtime_error("Offset fetch returned empty — check imtheo.lol response format");
    
    return loadedVersionSpecific;
}
