// main.cpp — dm-reader entry point
//
// Usage:
//   dm-reader.exe [--out sourcemap.json] [--stubs <dir>] [--poll-ms 500] [--pid <pid>]
//
// Finds Roblox, fetches live offsets, walks the DataModel, and writes
// sourcemap.json on first run then again whenever the tree changes.
// The VS Code extension just spawns this process and watches the output file.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "memory.hpp"
#include "offsets.hpp"
#include "instance.hpp"
#include "sourcemap.hpp"
#include "serve.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#include <windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <mutex>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static int find_roblox_pid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snap, &entry)) { CloseHandle(snap); return 0; }

    std::vector<int> pids;
    do {
        std::wstring exe = entry.szExeFile;
        if (exe == L"RobloxPlayerBeta.exe") {
            pids.push_back(static_cast<int>(entry.th32ProcessID));
        }
    } while (Process32NextW(snap, &entry));
    CloseHandle(snap);

    if (pids.empty()) return 0;

    // Prioritize PIDs with valid DataModel if offsets are available
    if (!g_offsets.empty()) {
        for (int pid : pids) {
            try {
                Process proc(pid);
                if (find_datamodel(proc)) {
                    return pid;
                }
            } catch (...) {}
        }
    }

    return pids[0];
}

static bool write_file(const std::string& path, const std::string& content) {
    namespace fs = std::filesystem;
    try {
        fs::path p(path);
        if (p.has_parent_path()) {
            fs::create_directories(p.parent_path());
        }
        std::string tmpPath = path + ".tmp";
        {
            std::ofstream f(tmpPath, std::ios::out | std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f.write(content.data(), content.size());
            f.flush();
        }
        std::error_code ec;
        fs::rename(tmpPath, p, ec);
        if (ec) {
            fs::copy_file(tmpPath, p, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmpPath, ec);
        }
        fs::last_write_time(p, fs::file_time_type::clock::now(), ec);
        return true;
    } catch (...) {
        return false;
    }
}


static void list_clients() {
    g_quiet = true;
    try {
        fetch_offsets("");
    } catch (...) {}

    nlohmann::json clientsJson = nlohmann::json::array();

    // Scan all processes
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        std::cout << "[]\n";
        return;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snap, &entry)) {
        CloseHandle(snap);
        std::cout << "[]\n";
        return;
    }

    std::vector<int> pids;
    do {
        if (std::wstring(entry.szExeFile) == L"RobloxPlayerBeta.exe") {
            pids.push_back(static_cast<int>(entry.th32ProcessID));
        }
    } while (Process32NextW(snap, &entry));
    CloseHandle(snap);

    for (int pid : pids) {
        try {
            Process proc(pid);
            std::string exeHash = proc.get_exe_hash();
            std::string versionHash = proc.get_version_hash();
            if (versionHash.empty()) {
                versionHash = get_cached_version(exeHash);
            }
            if (!versionHash.empty()) {
                try {
                    fetch_offsets(versionHash);
                    save_cached_version(exeHash, versionHash);
                } catch (...) {}
            }
            auto dm = find_datamodel(proc);

            std::int64_t placeId = 0;
            std::string playerName = "";
            std::int64_t userId = 0;
            bool dmFound = false;

            if (dm) {
                dmFound = true;
                placeId = proc.read<std::int64_t>(dm->addr + offset("DataModel", "PlaceId"));
                auto players = dm->FindFirstChildOfClass("Players");
                if (players) {
                    std::uintptr_t lpAddr = proc.read_ptr(players->addr + offset("Player", "LocalPlayer"));
                    if (lpAddr) {
                        playerName = RBXInstance{lpAddr, &proc}.Name();
                        userId = proc.read<std::int64_t>(lpAddr + offset("Player", "UserId"));
                    }
                }
            }

            clientsJson.push_back({
                {"pid", pid},
                {"placeId", placeId},
                {"name", playerName.empty() ? "Roblox Client" : playerName},
                {"userId", userId},
                {"versionHash", versionHash},
                {"dataModelFound", dmFound}
            });
        } catch (...) {
            // Include client even if opening process failed
            clientsJson.push_back({
                {"pid", pid},
                {"placeId", 0},
                {"name", "Roblox Client"},
                {"userId", 0},
                {"versionHash", ""},
                {"dataModelFound", false}
            });
        }
    }

    std::cout << clientsJson.dump(2) << std::endl;
}

static void log(const char* msg) {
    std::cout << "[dm-reader] " << msg << "\n" << std::flush;
}

static void clear_stubs_dir(const std::string& stub_dir, bool emit_stubs) {
    if (!emit_stubs || stub_dir.empty()) return;
    namespace fs = std::filesystem;
    try {
        if (fs::exists(stub_dir)) {
            fs::remove_all(stub_dir);
        }
        fs::create_directories(stub_dir);
        log("Cleared stubs directory.");
    } catch (const std::exception& e) {
        std::cerr << "[dm-reader] Failed to clear stubs directory: " << e.what() << "\n";
    }
}

static std::string g_cachedTree = "{}";
static std::string g_cachedInfo = "{}";
static std::mutex g_serveMutex;

static void serve_http(int port) {
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
    
    SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    
    // Allow port reuse
    int opt = 1;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
    
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;  // Listen on all interfaces (important for remote access)
    addr.sin_port = htons(port);
    
    if (bind(listenSock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "[dm-reader] Failed to bind port " << port << "\n";
        return;
    }
    listen(listenSock, 5);
    std::cout << "[dm-reader] HTTP server listening on port " << port << "\n" << std::flush;
    
    while (true) {
        SOCKET clientSock = accept(listenSock, nullptr, nullptr);
        if (clientSock == INVALID_SOCKET) continue;
        
        // Read request (simple: just read first line)
        char buf[4096] = {};
        recv(clientSock, buf, sizeof(buf) - 1, 0);
        std::string request(buf);
        
        std::string body;
        std::string contentType = "application/json";
        int status = 200;
        
        if (request.find("GET /data") == 0 || request.find("GET /data ") != std::string::npos) {
            std::lock_guard<std::mutex> lock(g_serveMutex);
            body = g_cachedTree;
        } else if (request.find("GET /info") == 0 || request.find("GET /info ") != std::string::npos) {
            std::lock_guard<std::mutex> lock(g_serveMutex);
            body = g_cachedInfo;
        } else {
            status = 404;
            body = "{\"error\":\"not found\"}";
        }
        
        // Send HTTP response
        std::string response = "HTTP/1.1 " + std::to_string(status) + " OK\r\n"
            "Content-Type: " + contentType + "\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Content-Length: " + std::to_string(body.size()) + "\r\n"
            "Connection: close\r\n"
            "\r\n" + body;
        
        send(clientSock, response.c_str(), (int)response.size(), 0);
        closesocket(clientSock);
    }
    
    closesocket(listenSock);
    WSACleanup();
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--clients") {
            g_quiet = true;
            try {
                fetch_offsets();
                list_clients();
            } catch (...) {
                std::cout << "[]\n";
            }
            return 0;
        }
    }

    std::string outPath  = "sourcemap.json";
    std::string stubDir  = "stubs";
    int         pollMs   = 500;
    int         pid      = 0;
    bool        emitStubs = true;
    std::string customVersionHash = "";
    bool        serveMode = false;
    int         servePort = 1373;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--out"      && i+1 < argc) { outPath  = argv[++i]; }
        else if (arg == "--stubs"    && i+1 < argc) {
            stubDir  = argv[++i];
            emitStubs = !stubDir.empty();
        }
        else if (arg == "--no-stubs") { emitStubs = false; }
        else if (arg == "--poll-ms"  && i+1 < argc) { pollMs   = std::stoi(argv[++i]); }
        else if (arg == "--pid"      && i+1 < argc) { pid      = std::stoi(argv[++i]); }
        else if (arg == "--version"  && i+1 < argc) { customVersionHash = argv[++i]; }
        else if (arg == "--serve")   { serveMode = true; }
        else if (arg == "--serve-port" && i+1 < argc) { servePort = std::stoi(argv[++i]); }
    }

    // Initial offset fetch so find_datamodel has working offset table
    try {
        fetch_offsets(customVersionHash);
    } catch (...) {}

    // Write empty sourcemap and clear stubs on startup to reset LSP state
    write_file(outPath, "{\n  \"name\": \"game\",\n  \"className\": \"DataModel\"\n}\n");
    clear_stubs_dir(stubDir, emitStubs);
    std::cout << "[dm-reader] Wrote reset sourcemap (Startup)\n" << std::flush;

    // 1. Find Roblox
    if (!pid) {
        log("Looking for RobloxPlayerBeta.exe...");
        while (!pid) {
            pid = find_roblox_pid();
            if (!pid) {
                log("Roblox not found, retrying in 2s...");
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        }
        std::cout << "[dm-reader] Found Roblox PID: " << pid << "\n" << std::flush;
    }

    // 2. Open process & fetch version offsets
    std::unique_ptr<Process> proc;
    try {
        proc = std::make_unique<Process>(pid);
        std::string imagePath = proc->get_image_path();
        std::string exeHash = proc->get_exe_hash();
        std::string versionHash = customVersionHash;
        if (versionHash.empty()) {
            versionHash = proc->get_version_hash();
        }
        if (versionHash.empty()) {
            versionHash = get_cached_version(exeHash);
            if (!versionHash.empty()) {
                std::cout << "[dm-reader] Loaded version hash from persistent cache: " << versionHash << "\n" << std::flush;
            }
        }

        if (!imagePath.empty()) {
            std::cout << "[dm-reader] Process path: " << imagePath << "\n" << std::flush;
        }
        if (!versionHash.empty()) {
            std::cout << "[dm-reader] Using Roblox version hash: " << versionHash << "\n" << std::flush;
        }
        try {
            fetch_offsets(versionHash);
            if (!versionHash.empty() && !exeHash.empty()) {
                save_cached_version(exeHash, versionHash);
            }
            log("Offsets loaded.");
        } catch (const std::exception& e) {
            std::cerr << "[dm-reader] Warning: Offset fetch failed (" << e.what() << "). Will retry when DataModel is polled.\n" << std::flush;
        }
        log("Process opened.");
        clear_stubs_dir(stubDir, emitStubs);
    } catch (const std::exception& e) {
        std::cerr << "[dm-reader] Failed to open process: " << e.what() << "\n" << std::flush;
    }

    // 4. Poll loop
    std::uintptr_t lastDmAddr = 0;
    std::string lastJson;
    log("Starting poll loop...");

    if (serveMode) {
        // Start HTTP server in background thread
        std::thread httpThread(serve_http, servePort);
        httpThread.detach();
        
        while (true) {
            try {
                auto dm = find_datamodel(*proc);
                if (dm && !is_lua_app(*dm)) {
                    auto tree = serve::build_serve_tree(*dm);
                    std::string treeStr = tree.dump();
                    
                    // Build info
                    nlohmann::json info;
                    info["pid"] = pid;
                    info["connected"] = true;
                    
                    auto players = dm->FindFirstChildOfClass("Players");
                    if (players) {
                        std::uintptr_t lpAddr = proc->read_ptr(players->addr + offset("Player", "LocalPlayer"));
                        if (lpAddr) {
                            info["username"] = RBXInstance{lpAddr, proc.get()}.Name();
                            info["userId"] = proc->read<std::int64_t>(lpAddr + offset("Player", "UserId"));
                        }
                    }
                    
                    {
                        std::lock_guard<std::mutex> lock(g_serveMutex);
                        g_cachedTree = treeStr;
                        g_cachedInfo = info.dump();
                    }
                } else {
                    std::lock_guard<std::mutex> lock(g_serveMutex);
                    g_cachedTree = "{\"Name\":\"game\",\"ClassName\":\"DataModel\",\"Children\":[]}";
                    g_cachedInfo = "{\"connected\":false}";
                }
            } catch (const std::exception& e) {
                if (proc && proc->is_alive()) {
                    std::cerr << "[dm-reader] Transient read error: " << e.what() << "\n";
                    std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                    continue;
                }
                
                std::lock_guard<std::mutex> lock(g_serveMutex);
                g_cachedTree = "{\"Name\":\"game\",\"ClassName\":\"DataModel\",\"Children\":[]}";
                g_cachedInfo = "{\"connected\":false}";
                
                pid = 0;
                proc = nullptr;
                while (!pid) {
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                    pid = find_roblox_pid();
                }
                std::cout << "[dm-reader] Reconnected to PID: " << pid << "\n" << std::flush;
                try {
                    proc = std::make_unique<Process>(pid);
                    std::string versionHash = proc->get_version_hash();
                    if (!versionHash.empty()) {
                        std::cout << "[dm-reader] Reconnected version hash: " << versionHash << "\n" << std::flush;
                    }
                    fetch_offsets(versionHash);
                } catch (...) { pid = 0; }
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        }
    }

    while (true) {
        try {
            auto dm = find_datamodel(*proc);
            if (!dm) {
                if (!lastJson.empty()) {
                    write_file(outPath, "{\n  \"name\": \"game\",\n  \"className\": \"DataModel\"\n}\n");
                    clear_stubs_dir(stubDir, emitStubs);
                    lastJson.clear();
                    lastDmAddr = 0;
                    std::cout << "[dm-reader] Wrote reset sourcemap (DataModel lost)\n" << std::flush;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                continue;
            }

            // Don't touch the sourcemap when on the Roblox home screen (LuaApp).
            if (is_lua_app(*dm)) {
                if (!lastJson.empty()) {
                    write_file(outPath, "{\n  \"name\": \"game\",\n  \"className\": \"DataModel\"\n}\n");
                    clear_stubs_dir(stubDir, emitStubs);
                    lastJson.clear();
                    lastDmAddr = 0;
                    std::cout << "[dm-reader] Wrote reset sourcemap (LuaApp home screen)\n" << std::flush;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                continue;
            }

            // If DataModel address changed (e.g. joined a new place in the same client instance)
            if (dm->addr != lastDmAddr) {
                std::cout << "[dm-reader] DataModel changed (0x" << std::hex << lastDmAddr << " -> 0x" << dm->addr << std::dec << ")\n" << std::flush;
                auto players = dm->FindFirstChildOfClass("Players");
                if (players) {
                    std::uintptr_t lpAddr = proc->read_ptr(players->addr + offset("Player", "LocalPlayer"));
                    if (lpAddr) {
                        std::string pName = RBXInstance{lpAddr, proc.get()}.Name();
                        std::int64_t uId = proc->read<std::int64_t>(lpAddr + offset("Player", "UserId"));
                        if (uId > 0) {
                            std::cout << "[dm-reader] User ID: " << uId << "\n" << std::flush;
                        }
                        if (!pName.empty()) {
                            std::cout << "[dm-reader] Player Name: " << pName << "\n" << std::flush;
                        }
                    }
                }
                lastDmAddr = dm->addr;
                lastJson.clear();
                clear_stubs_dir(stubDir, emitStubs);
            }

            std::string json = build_sourcemap(*dm, stubDir, emitStubs);

            if (json != lastJson) {
                if (write_file(outPath, json)) {
                    std::cout << "[dm-reader] Wrote " << outPath << " ("
                              << json.size() << " bytes)\n" << std::flush;
                    lastJson = json;
                } else {
                    std::cerr << "[dm-reader] Failed to write " << outPath << "\n";
                }
            }
        } catch (const std::exception& e) {
            if (proc && proc->is_alive()) {
                // Process is still running — transient read error (e.g., place loading/teleport)
                std::cerr << "[dm-reader] Transient read error: " << e.what() << "\n";
                std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                continue;
            }

            // Process actually died — wait and try to find a new one
            std::cerr << "[dm-reader] Error: " << e.what() << "\n";
            std::cout << "[dm-reader] Disconnected from Roblox\n" << std::flush;
            pid  = 0;
            proc = nullptr;
            lastJson.clear();

            // Write empty sourcemap on disconnect to reset LSP state
            write_file(outPath, "{\n  \"name\": \"game\",\n  \"className\": \"DataModel\"\n}\n");
            clear_stubs_dir(stubDir, emitStubs);

            while (!pid) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                pid = find_roblox_pid();
            }
            std::cout << "[dm-reader] Reconnected to PID: " << pid << "\n" << std::flush;
            try {
                proc = std::make_unique<Process>(pid);
                std::string versionHash = proc->get_version_hash();
                if (!versionHash.empty()) {
                    std::cout << "[dm-reader] Reconnected version hash: " << versionHash << "\n" << std::flush;
                }
                fetch_offsets(versionHash);
                clear_stubs_dir(stubDir, emitStubs);
            } catch (...) {
                pid = 0;
            }
            continue;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
    }
}
