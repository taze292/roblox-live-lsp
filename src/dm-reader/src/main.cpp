// main.cpp — dm-reader entry point
//
// Usage:
//   dm-reader.exe [--out sourcemap.json] [--stubs <dir>] [--poll-ms 500] [--pid <pid>]
//
// Finds Roblox, fetches live offsets, walks the DataModel, and writes
// sourcemap.json on first run then again whenever the tree changes.
// The VS Code extension just spawns this process and watches the output file.

#include "memory.hpp"
#include "offsets.hpp"
#include "instance.hpp"
#include "sourcemap.hpp"

#include <windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static int find_roblox_pid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snap, &entry)) { CloseHandle(snap); return 0; }

    do {
        if (std::wstring(entry.szExeFile) == L"RobloxPlayerBeta.exe") {
            CloseHandle(snap);
            return static_cast<int>(entry.th32ProcessID);
        }
    } while (Process32NextW(snap, &entry));

    CloseHandle(snap);
    return 0;
}

static bool write_file(const std::string& path, const std::string& content) {
    std::ofstream f(path, std::ios::out | std::ios::trunc);
    if (!f) return false;
    f << content;
    return true;
}

static void log(const char* msg) {
    std::cout << "[dm-reader] " << msg << "\n" << std::flush;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    std::string outPath  = "sourcemap.json";
    std::string stubDir  = "stubs";
    int         pollMs   = 500;
    int         pid      = 0;
    bool        emitStubs = true;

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
    }

    // 1. Fetch offsets
    log("Fetching offsets from imtheo.lol...");
    try {
        fetch_offsets();
        log("Offsets loaded.");
    } catch (const std::exception& e) {
        std::cerr << "[dm-reader] Offset fetch failed: " << e.what() << "\n";
        return 1;
    }

    // 2. Find Roblox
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

    // 3. Open process
    std::unique_ptr<Process> proc;
    try {
        proc = std::make_unique<Process>(pid);
        log("Process opened.");
    } catch (const std::exception& e) {
        std::cerr << "[dm-reader] Failed to open process: " << e.what() << "\n";
        return 1;
    }

    // 4. Poll loop
    std::string lastJson;
    log("Starting poll loop...");

    while (true) {
        try {
            auto dm = find_datamodel(*proc);
            if (!dm) {
                log("DataModel not found, waiting...");
                std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                continue;
            }

            // Don't touch the sourcemap when on the Roblox home screen (LuaApp).
            if (is_lua_app(*dm)) {
                log("LuaApp (home screen) detected — skipping sourcemap write.");
                lastJson.clear(); // force a fresh write when a real game loads
                std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                continue;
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
            // Process likely died — wait and try to find a new one
            std::cerr << "[dm-reader] Error: " << e.what() << "\n";
            pid  = 0;
            proc = nullptr;
            lastJson.clear();

            while (!pid) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                pid = find_roblox_pid();
            }
            std::cout << "[dm-reader] Reconnected to PID: " << pid << "\n" << std::flush;
            try {
                proc = std::make_unique<Process>(pid);
            } catch (...) {
                pid = 0;
            }
            continue;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
    }
}
