#include "EmbeddedDmReader.hpp"

#ifdef _WIN32
#include "Platform/RobloxPlatform.hpp"
#include "LSP/Workspace.hpp"
#include "instance.hpp"
#include "offset_loader.hpp"
#include "memory.hpp"
#include "stub_gen.hpp"
#include "LSP/LanguageServer.hpp"

#include <thread>
#include <atomic>
#include <iostream>
#include <chrono>

static std::atomic<bool> g_stopPolling{false};
static std::thread g_pollThread;



#include <random>

static std::string generate_uuid() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<> dis(0, 15);
    static std::uniform_int_distribution<> dis2(8, 11);

    const char* v = "0123456789abcdef";
    std::string res;
    for (int i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            res += '-';
        } else if (i == 14) {
            res += '4';
        } else if (i == 19) {
            res += v[dis2(gen)];
        } else {
            res += v[dis(gen)];
        }
    }
    return res;
}

static inline void hash_combine(size_t& seed, size_t value) {
    seed ^= value + 0x9e3779b9 + (seed << 6) + (seed >> 2);
}

struct CachedModule {
    size_t hash;
    std::string source;
    std::string bytecode;
};
static std::unordered_map<uintptr_t, CachedModule> g_stubCache;

static bool discover_bytecode_offsets(const RBXInstance& dm) {
    auto packages = dm.FindFirstChildOfClass("CorePackages");
    for (const char* name : {"Workspace", "Packages"}) {
        if (!packages) return false;
        packages = packages->FindFirstChild(name);
    }
    if (!packages) return false;
    auto core = packages->FindFirstChild("UserLib");
    if (!core || core->ClassName() != "ModuleScript") return false;

    unsigned checked = 0;
    for (const auto& other : packages->GetChildren()) {
        if (other.addr == core->addr || other.ClassName() != "ModuleScript") continue;
        try {
            if (bc::decode_and_parse(core->RawBytecode()) && bc::decode_and_parse(other.RawBytecode()))
                return true;
        } catch (const std::exception&) {}

        if (auto layout = find_module_bytecode_layout(*core, other)) {
            g_offsets["ModuleScript"]["ByteCode"] = layout->first;
            g_offsets["ByteCode"]["Pointer"] = layout->second;
            g_offsets["ByteCode"]["Size"] = layout->second + 0x10;
            std::cerr << "[External] Discovered ModuleScript bytecode offsets using UserLib and " << other.Name()
                      << ": module=" << layout->first << ", data=" << layout->second
                      << ", size=" << layout->second + 0x10 << "\n";
            return true;
        }
        if (++checked == 8) break;
    }
    if (!checked) return false;
    std::cerr << "[External] No unique bytecode layout shared by CorePackages modules\n";
    return true;
}

static PluginNode* build_plugin_node(const RBXInstance& inst, Luau::TypedAllocator<PluginNode>& alloc, std::unordered_map<std::string, std::string>& sources, std::unordered_map<std::string, std::string>& bytecodes, const std::string& nameOverride, const std::string& sessionUuid, size_t& outHash) {
    std::string name = nameOverride.empty() ? inst.Name() : nameOverride;
    std::string className = inst.ClassName();

    if (className == "CorePackages") {
        return nullptr;
    }

    std::vector<std::string> filePaths;

    if (className == "ModuleScript" && !inst.is_under_core_gui_or_packages()) {
        try {
            auto raw_bytes = inst.RawBytecode();
            if (!raw_bytes.empty()) {

                size_t bcHash = 0;
                for (size_t i = 0; i < raw_bytes.size(); i += 64) {
                    hash_combine(bcHash, std::hash<uint8_t>{}(raw_bytes[i]));
                }
                hash_combine(bcHash, raw_bytes.size());

                auto cacheIt = g_stubCache.find(inst.addr);
                if (cacheIt == g_stubCache.end() || cacheIt->second.hash != bcHash) {
                    std::vector<uint8_t> decoded;
                    auto source = stub::process_module_script(raw_bytes, name, &decoded);
                    g_stubCache[inst.addr] = {bcHash, std::move(source), stub::base64_encode(decoded)};
                    cacheIt = g_stubCache.find(inst.addr);
                }
                if (!cacheIt->second.source.empty()) {
                    auto uri = Uri::parse("luau-internal-source://bytecode/" + sessionUuid + "/" + std::to_string(inst.addr));
                    uri.path += "/" + name + ".luau";
                    filePaths.push_back(uri.toString());
                    sources.insert_or_assign(uri.toString(), cacheIt->second.source);
                    bytecodes.insert_or_assign(uri.toString(), cacheIt->second.bytecode);
                    hash_combine(outHash, bcHash);
                }
            }
        } catch (...) {

        }
    }

    if (className == "LocalScript" || className == "Script" || className == "ModuleScript") {
        filePaths.push_back("internal://" + sessionUuid + "/" + inst.GetFullName());
    }

    std::vector<PluginNode*> children;

    if (className == "Players") {
        for (auto& child : inst.GetChildren()) {
            size_t childHash = 0;
            auto childNode = build_plugin_node(child, alloc, sources, bytecodes, "", sessionUuid, childHash);
            if (childNode) { children.push_back(childNode); hash_combine(outHash, childHash); }
        }
        std::uintptr_t lpAddr = 0;
        try { lpAddr = inst.proc->read_ptr(inst.addr + offset("Player", "LocalPlayer")); } catch (...) {}
        if (lpAddr) {
            RBXInstance lpInst{lpAddr, inst.proc};
            size_t lpHash = 0;
            auto lpNode = build_plugin_node(lpInst, alloc, sources, bytecodes, "LocalPlayer", sessionUuid, lpHash);
            if (lpNode) { children.push_back(lpNode); hash_combine(outHash, lpHash); }
        }
    } else if (className == "Player") {
        for (auto& child : inst.GetChildren()) {
            size_t childHash = 0;
            auto childNode = build_plugin_node(child, alloc, sources, bytecodes, "", sessionUuid, childHash);
            if (childNode) { children.push_back(childNode); hash_combine(outHash, childHash); }
        }
        std::uintptr_t charAddr = 0;
        try { charAddr = inst.proc->read_ptr(inst.addr + offset("Player", "ModelInstance")); } catch (...) {}
        if (charAddr) {
            RBXInstance charInst{charAddr, inst.proc};
            size_t charHash = 0;
            auto charNode = build_plugin_node(charInst, alloc, sources, bytecodes, "Character", sessionUuid, charHash);
            if (charNode) { children.push_back(charNode); hash_combine(outHash, charHash); }
        }
    } else {
        for (const auto& child : inst.GetChildren()) {
            size_t childHash = 0;
            auto childNode = build_plugin_node(child, alloc, sources, bytecodes, "", sessionUuid, childHash);
            if (childNode) { children.push_back(childNode); hash_combine(outHash, childHash); }
        }
    }

    hash_combine(outHash, std::hash<std::string>{}(name));
    hash_combine(outHash, std::hash<std::string>{}(className));
    hash_combine(outHash, children.size());

    return alloc.allocate(PluginNode{name, className, "", filePaths, children, true});
}

#include <tlhelp32.h>

static int findRobloxPid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snap, &entry)) {
        CloseHandle(snap);
        return 0;
    }

    int result = 0;
    do {
        if (std::wstring(entry.szExeFile) == L"RobloxPlayerBeta.exe" || std::wstring(entry.szExeFile) == L"RobloxStudioBeta.exe") {
            result = static_cast<int>(entry.th32ProcessID);
            break;
        }
    } while (Process32NextW(snap, &entry));

    CloseHandle(snap);
    return result;
}

void EmbeddedDmReader::startPolling(WorkspaceFolder* workspace, const RobloxProcessInfo& processInfo) {
    stopPolling(workspace);
    if (processInfo.pid <= 0 && !processInfo.autoDetect) return;
    g_stopPolling = false;

    std::string sessionUuid = generate_uuid();
    g_pollThread = std::thread([workspace, processInfo, sessionUuid]() {
        int currentPid = processInfo.pid;
        std::cerr << "[External] Started polling thread, target PID " << currentPid << "\n" << std::flush;

        std::uintptr_t lastDmAddr = 0;
        size_t lastHash = 0;
        std::string currentVersionHash = processInfo.versionHash;
        bool offsetsLoaded = false;
        std::string executableHash;
        auto nextOffsetAttempt = std::chrono::steady_clock::time_point{};
        bool bytecodeOffsetsChecked = false;
        int unchangedCount = 0;
        int missingDataModelCount = 0;
        bool dataModelConnected = false;

        auto publishDisconnected = [&]() {
            if (!dataModelConnected)
                return;

            dataModelConnected = false;
            lastDmAddr = 0;
            lastHash = 0;
            missingDataModelCount = 0;
            g_stubCache.clear();
            if (workspace && workspace->client) {
                nlohmann::json info = {
                    {"pid", 0},
                    {"status", "disconnected"}
                };
                workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
            }
        };

        while (!g_stopPolling) {
            if (currentPid == 0) {
                if (!processInfo.autoDetect) break;
                currentPid = findRobloxPid();
                if (currentPid == 0) {
                    for (int i = 0; i < 10 && !g_stopPolling; ++i) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    continue;
                }
                std::cerr << "[External] Auto-detected Roblox PID: " << currentPid << "\n" << std::flush;
                if (workspace && workspace->client) {
                    nlohmann::json info = {
                        {"pid", currentPid},
                        {"status", "syncing"}
                    };
                    workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                }
                offsetsLoaded = false;
                executableHash.clear();
                nextOffsetAttempt = {};
            }

            try {
                auto t_loopStart = std::chrono::steady_clock::now();
                Process proc(currentPid);

                if (!offsetsLoaded) {
                    bytecodeOffsetsChecked = false;
                    auto t0 = std::chrono::steady_clock::now();
                    if (std::chrono::steady_clock::now() < nextOffsetAttempt) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        continue;
                    }
                    nextOffsetAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                    std::string procVersion = proc.get_version_hash();
                    if (executableHash.empty()) executableHash = proc.get_exe_hash();

                    std::string hashToUse = currentVersionHash;
                    if (hashToUse.empty() && !procVersion.empty()) {
                        hashToUse = procVersion;
                    }

                    std::cerr << "[External] Fetching offsets (hash=" << hashToUse << ")...\n" << std::flush;
                    bool versionSpecific = load_offsets(proc, hashToUse, executableHash, g_stopPolling);
                    auto t1 = std::chrono::steady_clock::now();
                    std::cerr << "[External] Offsets loaded in " << std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count() << "ms\n" << std::flush;

                    if (!versionSpecific && !hashToUse.empty() && workspace && workspace->client) {
                        nlohmann::json warn = {
                            {"status", "warning"},
                            {"message", "Roblox version '" + hashToUse + "' has no offsets available. You may be on a non-LIVE channel build. Only the LIVE channel is supported."}
                        };
                        workspace->client->sendNotification("$/roblox/dmReaderInfo", warn);
                    }

                    offsetsLoaded = true;
                }
                auto t_dmFind = std::chrono::steady_clock::now();
                auto dm = find_datamodel(proc);
                if (!dm) {
                    if (++missingDataModelCount >= 2)
                        publishDisconnected();
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }
                auto t_dmFound = std::chrono::steady_clock::now();

                if (is_lua_app(*dm)) {
                    if (++missingDataModelCount >= 2)
                        publishDisconnected();
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }
                missingDataModelCount = 0;

                if (!bytecodeOffsetsChecked) {
                    bytecodeOffsetsChecked = discover_bytecode_offsets(*dm);
                    if (bytecodeOffsetsChecked) save_offset_cache(executableHash);
                }

                auto t_treeBuild = std::chrono::steady_clock::now();
                Luau::TypedAllocator<PluginNode> newAlloc;
                size_t currentHash = 0;
                std::unordered_map<std::string, std::string> sources, bytecodes;
                PluginNode* tree = build_plugin_node(*dm, newAlloc, sources, bytecodes, "game", sessionUuid, currentHash);
                auto t_treeBuilt = std::chrono::steady_clock::now();

                if (currentHash != lastHash || dm->addr != lastDmAddr) {
                    lastHash = currentHash;
                    lastDmAddr = dm->addr;
                    unchangedCount = 0;
                    auto findMs = std::chrono::duration_cast<std::chrono::milliseconds>(t_dmFound - t_dmFind).count();
                    auto buildMs = std::chrono::duration_cast<std::chrono::milliseconds>(t_treeBuilt - t_treeBuild).count();
                    std::cerr << "[External] Tree changed! find_dm=" << findMs << "ms, build_tree=" << buildMs << "ms\n" << std::flush;

                    std::string playerName = "";
                    std::int64_t userId = 0;
                    auto players = dm->FindFirstChildOfClass("Players");
                    if (players) {
                        try {
                            auto lpAddr = proc.read_ptr(players->addr + offset("Player", "LocalPlayer"));
                            if (lpAddr) {
                                playerName = RBXInstance{lpAddr, &proc}.Name();
                                if (g_offsets.at("Player").count("UserId"))
                                    userId = proc.read<std::int64_t>(lpAddr + offset("Player", "UserId"));
                            }
                        } catch (const std::exception&) {}
                    }

                    if (workspace && workspace->client) {
                        auto rbxPlatform = dynamic_cast<RobloxPlatform*>(workspace->platform.get());
                        if (rbxPlatform) {
                            {
                                std::lock_guard<std::mutex> lock(rbxPlatform->pendingPluginMutex);
                                rbxPlatform->pendingPluginData = std::nullopt;
                                rbxPlatform->pendingPluginData = RobloxPlatform::PendingPluginData{tree, std::move(newAlloc), std::move(sources), std::move(bytecodes)};
                            }
                            workspace->client->sendNotification("$/roblox/dmReaderTreeChanged", {});
                        }

                        auto t_end = std::chrono::steady_clock::now();
                        auto totalMs = std::chrono::duration_cast<std::chrono::milliseconds>(t_end - t_loopStart).count();
                        std::cerr << "[External] Total poll cycle: " << totalMs << "ms (queued for hydration)\n" << std::flush;

                        nlohmann::json info = {
                            {"pid", currentPid},
                            {"username", playerName},
                            {"userId", userId},
                            {"status", "done"}
                        };
                        workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                        dataModelConnected = true;
                    }
                } else {
                    unchangedCount = std::min(unchangedCount + 1, 10);
                }

            } catch (const std::exception& e) {
                std::cerr << "[External] Read error: " << e.what() << "\n" << std::flush;
                try {
                    if (!Process(currentPid).is_alive()) {
                        std::cerr << "[External] Roblox PID " << currentPid << " died. Waiting for new process...\n" << std::flush;
                        publishDisconnected();
                        currentPid = 0;
                        lastDmAddr = 0;
                        lastHash = 0;
                        g_stubCache.clear();
                    }
                } catch (...) {
                    publishDisconnected();
                    currentPid = 0;
                    lastDmAddr = 0;
                    lastHash = 0;
                    g_stubCache.clear();
                }
            }

            int sleepMs = 500 + unchangedCount * 150;
            for (int i = 0; i < sleepMs / 100 && !g_stopPolling; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

void EmbeddedDmReader::stopPolling(WorkspaceFolder* workspace) {
    g_stopPolling = true;
    if (g_pollThread.joinable()) {
        g_pollThread.join();
    }
}

#endif
