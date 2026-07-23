#include "EmbeddedDmReader.hpp"

#ifdef _WIN32
#include "Platform/RobloxPlatform.hpp"
#include "LSP/Workspace.hpp"
#include "instance.hpp"
#include "offsets.hpp"
#include "memory.hpp"
#include "stub_gen.hpp"
#include "LSP/LanguageServer.hpp"

#include <thread>
#include <atomic>
#include <iostream>
#include <chrono>
#include <filesystem>

static std::atomic<bool> g_stopPolling{false};
static std::thread g_pollThread;

static bool isAbsolutePath(const std::string& path)
{
    if (path.length() >= 2 && path[1] == ':')
        return true;
    if (path.length() >= 1 && (path[0] == '/' || path[0] == '\\'))
        return true;
    return false;
}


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

static PluginNode* build_plugin_node(const RBXInstance& inst, Luau::TypedAllocator<PluginNode>& alloc, const std::string& stubDir, const std::string& nameOverride, const std::string& sessionUuid) {
    std::string name = nameOverride.empty() ? inst.Name() : nameOverride;
    std::string className = inst.ClassName();
    
    // Skip building CorePackages entirely since they bloat the LSP tree and autocomplete
    if (className == "CorePackages") {
        return nullptr;
    }
    
    std::vector<std::string> filePaths;
    
    // Generate stubs for ModuleScripts
    if (!stubDir.empty() && className == "ModuleScript" && !inst.is_under_core_gui_or_packages()) {
        try {
            auto raw_bytes = inst.RawBytecode();
            if (!raw_bytes.empty()) {
                std::string stub_path = stub::process_module_script(raw_bytes, name, inst.addr, stubDir);
                if (!stub_path.empty()) {
                    std::filesystem::path p(stub_path);
                    std::string esc_path = std::filesystem::absolute(p).generic_string();
                    filePaths.push_back(esc_path);
                }
            }
        } catch (...) {
            // Ignore stub errors
        }
    }
    
    // Virtual script paths
    if (className == "LocalScript" || className == "Script" || className == "ModuleScript") {
        filePaths.push_back("internal://" + sessionUuid + "/" + inst.GetFullName());
    }
    
    // Local stub paths fallback
    if (!stubDir.empty()) {
        std::string expectedStub = stubDir + "/" + name;
        if (className == "ModuleScript") {
            expectedStub += ".luau";
            if (std::filesystem::exists(expectedStub)) {
                filePaths.push_back(expectedStub);
            } else {
                expectedStub = stubDir + "/" + name + "/init.luau";
                if (std::filesystem::exists(expectedStub)) {
                    filePaths.push_back(expectedStub);
                }
            }
        } else if (className == "LocalScript" || className == "Script") {
            expectedStub += ".server.luau";
            if (std::filesystem::exists(expectedStub)) {
                filePaths.push_back(expectedStub);
            }
        }
    }
    
    std::vector<PluginNode*> children;
    
    if (className == "Players") {
        for (auto& child : inst.GetChildren()) {
            auto childNode = build_plugin_node(child, alloc, stubDir, "", sessionUuid);
            if (childNode) children.push_back(childNode);
        }
        std::uintptr_t lpAddr = 0;
        try { lpAddr = inst.proc->read_ptr(inst.addr + offset("Player", "LocalPlayer")); } catch (...) {}
        if (lpAddr) {
            RBXInstance lpInst{lpAddr, inst.proc};
            auto lpNode = build_plugin_node(lpInst, alloc, stubDir, "LocalPlayer", sessionUuid);
            if (lpNode) children.push_back(lpNode);
        }
    } else if (className == "Player") {
        for (auto& child : inst.GetChildren()) {
            auto childNode = build_plugin_node(child, alloc, stubDir, "", sessionUuid);
            if (childNode) children.push_back(childNode);
        }
        std::uintptr_t charAddr = 0;
        try { charAddr = inst.proc->read_ptr(inst.addr + offset("Player", "ModelInstance")); } catch (...) {}
        if (charAddr) {
            RBXInstance charInst{charAddr, inst.proc};
            auto charNode = build_plugin_node(charInst, alloc, stubDir, "Character", sessionUuid);
            if (charNode) children.push_back(charNode);
        }
    } else {
        for (const auto& child : inst.GetChildren()) {
            auto childNode = build_plugin_node(child, alloc, stubDir, "", sessionUuid);
            if (childNode) children.push_back(childNode);
        }
    }
    
    return alloc.allocate(PluginNode{name, className, filePaths, children});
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
    g_stopPolling = false;
    
    std::string sessionUuid = generate_uuid();
    g_pollThread = std::thread([workspace, processInfo, sessionUuid]() {
        int currentPid = processInfo.pid;
        std::cerr << "[EmbeddedDmReader] Started polling thread, target PID " << currentPid << "\n" << std::flush;
        
        std::uintptr_t lastDmAddr = 0;
        size_t lastHash = 0;
        std::string currentVersionHash = processInfo.versionHash;
        bool offsetsLoaded = false;
        
        while (!g_stopPolling) {
            if (currentPid == 0) {
                currentPid = findRobloxPid();
                if (currentPid == 0) {
                    for (int i = 0; i < 10 && !g_stopPolling; ++i) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    continue;
                }
                std::cerr << "[EmbeddedDmReader] Auto-detected Roblox PID: " << currentPid << "\n" << std::flush;
                if (workspace && workspace->client) {
                    nlohmann::json info = {
                        {"pid", currentPid},
                        {"status", "syncing"}
                    };
                    workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                }
                offsetsLoaded = false; // Need to re-load offsets for the new process
            }
            
            try {
                Process proc(currentPid);
                
                if (!offsetsLoaded) {
                    std::string procVersion = proc.get_version_hash();
                    if (procVersion.empty()) {
                        procVersion = get_cached_version(proc.get_exe_hash());
                    }
                    
                    std::string hashToUse = currentVersionHash;
                    if (hashToUse.empty() && !procVersion.empty()) {
                        hashToUse = procVersion;
                    }
                    
                    fetch_offsets(hashToUse);
                    if (!procVersion.empty()) {
                        save_cached_version(proc.get_exe_hash(), procVersion);
                    }
                    offsetsLoaded = true;
                }
                auto dm = find_datamodel(proc);
                if (!dm) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }
                
                // Skip LuaApp home screen
                if (is_lua_app(*dm)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }
                
                // Resolve stubDir
                std::string stubDir = processInfo.stubsDir;
                if (!stubDir.empty() && !isAbsolutePath(stubDir)) {
                    stubDir = workspace->rootUri.resolvePath(stubDir).fsPath();
                }
                
                Luau::TypedAllocator<PluginNode> newAlloc;
                PluginNode* tree = build_plugin_node(*dm, newAlloc, stubDir, "game", sessionUuid);
                
                size_t currentHash = 0;
                // Basic hash of number of nodes (just for PoC to prevent infinite re-parsing)
                std::function<void(const PluginNode*)> hashNode = [&](const PluginNode* n) {
                    if (!n) return;
                    currentHash ^= std::hash<std::string>{}(n->name);
                    for (const auto& c : n->children) hashNode(c);
                };
                hashNode(tree);
                
                if (currentHash != lastHash || dm->addr != lastDmAddr) {
                    lastHash = currentHash;
                    lastDmAddr = dm->addr;
                    std::cerr << "[EmbeddedDmReader] Tree changed, queuing applyPendingPluginData!\n"
                              << "currentHash=" << currentHash << " lastHash=" << lastHash << "\n"
                              << "dm->addr=" << dm->addr << " lastDmAddr=" << lastDmAddr << "\n" << std::flush;
                    
                    std::string playerName = "";
                    std::int64_t userId = 0;
                    auto players = dm->FindFirstChildOfClass("Players");
                    if (players) {
                        std::uintptr_t lpAddr = proc.read_ptr(players->addr + offset("Player", "LocalPlayer"));
                        if (lpAddr) {
                            playerName = RBXInstance{lpAddr, &proc}.Name();
                            userId = proc.read<std::int64_t>(lpAddr + offset("Player", "UserId"));
                        }
                    }
                    
                    if (workspace && workspace->client) {
                        auto rbxPlatform = dynamic_cast<RobloxPlatform*>(workspace->platform.get());
                        if (rbxPlatform) {
                            {
                                std::lock_guard<std::mutex> lock(rbxPlatform->pendingPluginMutex);
                                rbxPlatform->pendingPluginData = std::nullopt; // Prevents TypedAllocator move-assignment leak
                                rbxPlatform->pendingPluginData = RobloxPlatform::PendingPluginData{tree, std::move(newAlloc)};
                            }
                            workspace->client->sendNotification("$/roblox/dmReaderTreeChanged", {});
                        }
                        
                        nlohmann::json info = {
                            {"pid", currentPid},
                            {"username", playerName},
                            {"userId", userId},
                            {"status", "done"}
                        };
                        workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                    }
                }
                
            } catch (const std::exception& e) {
                std::cerr << "[EmbeddedDmReader] Read error: " << e.what() << "\n" << std::flush;
                try {
                    if (!Process(currentPid).is_alive()) {
                        std::cerr << "[EmbeddedDmReader] Roblox PID " << currentPid << " died. Waiting for new process...\n" << std::flush;
                        currentPid = 0;
                        lastDmAddr = 0;
                        lastHash = 0;
                        
                        if (workspace && workspace->client) {
                            nlohmann::json info = {
                                {"pid", 0},
                                {"status", "disconnected"}
                            };
                            workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                        }
                    }
                } catch (...) {
                    currentPid = 0;
                    lastDmAddr = 0;
                    lastHash = 0;
                    if (workspace && workspace->client) {
                        nlohmann::json info = {
                            {"pid", 0},
                            {"status", "disconnected"}
                        };
                        workspace->client->sendNotification("$/roblox/dmReaderInfo", info);
                    }
                }
            }
            for (int i = 0; i < 5 && !g_stopPolling; ++i) {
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

#endif // _WIN32
