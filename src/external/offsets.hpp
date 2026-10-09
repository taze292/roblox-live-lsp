#pragma once

#include "offset_cache.hpp"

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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wininet.h>
#include <iostream>
#pragma comment(lib, "wininet.lib")

namespace detail {

inline std::string wininet_get(const std::wstring& host, const std::wstring& path) {
    HINTERNET session = InternetOpenW(L"external/1.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!session) throw std::runtime_error("InternetOpen failed");

    DWORD timeout = 5000;
    InternetSetOptionW(session, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionW(session, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionW(session, INTERNET_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));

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
    bool readOk = true;
    while ((readOk = InternetReadFile(req, buf, sizeof(buf), &nread)) && nread) {
        if (body.size() + nread > 1024 * 1024) {
            InternetCloseHandle(req);
            InternetCloseHandle(conn);
            InternetCloseHandle(session);
            throw std::runtime_error("Offset response exceeds size limit");
        }
        body.append(buf, nread);
    }

    InternetCloseHandle(req);
    InternetCloseHandle(conn);
    InternetCloseHandle(session);
    if (!readOk) throw std::runtime_error("Offset response read failed");
    return body;
}

}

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
                std::cerr << "[external] Fetching version-specific offsets from: https://offsets.imtheo.lol" << pathStr << "\n" << std::flush;
                body = detail::wininet_get(L"offsets.imtheo.lol", wpath);
                loadedVersionSpecific = true;
                std::cerr << "[external] Successfully loaded version-specific offsets for " << versionHash << "\n" << std::flush;
                break;
            } catch (const std::exception& e) {
                std::cerr << "[external] Failed to fetch " << pathStr << ": " << e.what() << "\n" << std::flush;
            }
        }
    }

    if (!loadedVersionSpecific) {
        if (!versionHash.empty()) {
            std::cerr << "[external] WARNING: Roblox version '" << versionHash
                      << "' has no offsets available. You may be on a non-LIVE channel build.\n"
                      << "[external] Only the LIVE channel is supported. "
                      << "Please switch to the default Roblox channel.\n" << std::flush;
        }

        std::cerr << "[external] Fetching latest LIVE offsets from: https://offsets.imtheo.lol/Offsets.json\n" << std::flush;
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

    g_offsets = parse_offsets(doc);

    return loadedVersionSpecific;
}
