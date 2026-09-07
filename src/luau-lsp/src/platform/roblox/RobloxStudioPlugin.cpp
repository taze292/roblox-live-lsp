#include "LuauFileUtils.hpp"
#include "Platform/RobloxPlatform.hpp"

// --- external provider integration (begin) ---
#ifdef _WIN32
#include "EmbeddedDmReader.hpp"
#endif
// --- external provider integration (end) ---

#include "LSP/Utils.hpp"
#include "LSP/LanguageServer.hpp"
#include "LSP/Workspace.hpp"
#include "Luau/VisitType.h"

#include "stub_gen.hpp"
#include <algorithm>
#include <filesystem>
#include <chrono>

struct MarkRemoteFunctionsChecked final : Luau::TypeOnceVisitor
{
    MarkRemoteFunctionsChecked()
        : TypeOnceVisitor("MarkRemoteFunctionsChecked", true)
    {
    }

    bool visit(Luau::TypeId ty, const Luau::FunctionType&) override
    {
        if (!Luau::hasTag(ty, "RemoteTypeFunction"))
            Luau::attachTag(ty, "RemoteTypeFunction");
        return true;
    }
};

static bool mutateSourceNodeWithPluginInfo(
    SourceNode* sourceNode, const PluginNode* pluginInstance, Luau::TypedAllocator<SourceNode>& allocator, bool preserveMissingFilePaths = false)
{
    bool didUpdateSourcemap = false;
    if (!pluginInstance->debugId.empty())
        sourceNode->debugId = pluginInstance->debugId;
    sourceNode->childrenComplete = pluginInstance->childrenComplete;

    // Update paths if managed or syncing
    if ((!preserveMissingFilePaths || !pluginInstance->filePaths.empty()) && (sourceNode->pluginManaged || !pluginInstance->filePaths.empty()) &&
        sourceNode->filePaths != pluginInstance->filePaths)
    {
        didUpdateSourcemap = true;
        sourceNode->filePaths = pluginInstance->filePaths;
    }
    // Update class if managed (eg: renaming foo.client.lua to foo.server.luau needs the foo node to change class)
    if (sourceNode->pluginManaged && sourceNode->className != pluginInstance->className)
    {
        didUpdateSourcemap = true;
        sourceNode->className = pluginInstance->className;
    }

    std::unordered_set<std::string> pluginChildNames;
    for (const auto& dmChild : pluginInstance->children)
    {
        pluginChildNames.insert(dmChild->name);

        if (auto existingChildNode = sourceNode->findChild(dmChild->name))
        {
            // Hydrate the existing child with the plugin info
            didUpdateSourcemap |= mutateSourceNodeWithPluginInfo(*existingChildNode, dmChild, allocator, preserveMissingFilePaths);
        }
        else
        {
            // Create a new child for this plugin node
            auto childNode =
                allocator.allocate(SourceNode(dmChild->name, dmChild->className, {}, {}, false, dmChild->debugId, dmChild->childrenComplete));
            childNode->pluginManaged = true;
            mutateSourceNodeWithPluginInfo(childNode, dmChild, allocator, preserveMissingFilePaths);

            sourceNode->children.push_back(childNode);
            didUpdateSourcemap = true;
        }
    }

    // Prune plugin-managed children that no longer exist in the plugin info
    for (auto it = sourceNode->children.begin(); it != sourceNode->children.end();)
    {
        auto* child = *it;

        if (child->pluginManaged && pluginChildNames.find(child->name) == pluginChildNames.end())
        {
            // The pruned subtree stays allocated but becomes unreachable from the root, so
            // clearSourcemapTypes can no longer clear its cached types. Clear them now so a
            // retained reference to the node cannot resurrect types from a destroyed arena
            child->clearCachedTypes();
            it = sourceNode->children.erase(it);
            didUpdateSourcemap = true;
        }
        else
        {
            ++it;
        }
    }

    return didUpdateSourcemap;
}

PluginNode* PluginNode::fromJson(const json& j, Luau::TypedAllocator<PluginNode>& allocator)
{
    auto name = j.at("Name").get<std::string>();
    auto className = j.at("ClassName").get<std::string>();
    auto debugId = j.value("DebugId", "");
    auto childrenComplete = j.value("ChildrenComplete", true);
    std::vector<std::string> filePaths{};
    if (j.contains("FilePaths"))
    {
        for (auto& filePath : j.at("FilePaths"))
        {
            filePaths.emplace_back(Luau::FileUtils::normalizePath(resolvePath(filePath.get<std::string>())));
        }
    }

    std::vector<PluginNode*> children;
    if (j.contains("Children"))
    {
        for (auto& child : j.at("Children"))
        {
            children.emplace_back(PluginNode::fromJson(child, allocator));
        }
    }

    return allocator.allocate(
        PluginNode{std::move(name), std::move(className), std::move(debugId), std::move(filePaths), std::move(children), childrenComplete});
}

json PluginNode::toJson() const
{
    json result = {
        {"Name", name},
        {"ClassName", className},
        {"ChildrenComplete", childrenComplete},
        {"Children", json::array()},
    };
    if (!debugId.empty())
        result["DebugId"] = debugId;
    if (!filePaths.empty())
        result["FilePaths"] = filePaths;
    for (const auto* child : children)
        result["Children"].push_back(child->toJson());
    return result;
}

std::optional<json> RobloxPlatform::getDataModelTree() const
{
    if (!pluginInfo)
        return std::nullopt;
    return pluginInfo->toJson();
}

void RobloxPlatform::clearPluginManagedNodesFromSourcemap(SourceNode* sourceNode)
{
    for (auto it = sourceNode->children.begin(); it != sourceNode->children.end();)
    {
        auto* child = *it;

        if (child->pluginManaged)
        {
            child->clearCachedTypes();
            it = sourceNode->children.erase(it);
        }
        else
        {
            clearPluginManagedNodesFromSourcemap(child);
            ++it;
        }
    }
}

bool RobloxPlatform::hydrateSourcemapWithPluginInfo()
{
    auto t0 = std::chrono::steady_clock::now();
    if (!pluginInfo)
    {
        return false;
    }

    // If we don't have a sourcemap yet, we create a DataModel root node
    if (!rootSourceNode)
    {
        rootSourceNode = sourceNodeAllocator.allocate(SourceNode("game", "DataModel", {}, {}));
    }


    SourceNode* dataModelRoot = rootSourceNode;
    Luau::TypedAllocator<SourceNode>* allocator = &sourceNodeAllocator;
    if (rootSourceNode->className != "DataModel")
    {
        clearLiveDataModel();
        liveDataModelRoot = liveDataModelAllocator.allocate(SourceNode("game", "DataModel", {}, {}));
        dataModelRoot = liveDataModelRoot;
        allocator = &liveDataModelAllocator;
    }

    auto t1 = std::chrono::steady_clock::now();
    bool didUpdateSourcemap = mutateSourceNodeWithPluginInfo(dataModelRoot, pluginInfo, *allocator, pluginInfoIsOverlay);
    auto t2 = std::chrono::steady_clock::now();

    auto mutateMs = std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count();
    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[Hydrate] mutateSourceNode took " + std::to_string(mutateMs) + "ms");

    if (didUpdateSourcemap && !pluginInfoIsOverlay)
    {
        // Update the sourcemap file if needed (only for Studio Plugin, not the external provider)
        auto config = workspaceFolder->client->getConfiguration(workspaceFolder->rootUri);
        if (config.sourcemap.enabled && config.sourcemap.autogenerate)
        {
            auto sourcemapPath = workspaceFolder->rootUri.resolvePath(config.sourcemap.sourcemapFile);

            workspaceFolder->client->sendLogMessage(
                lsp::MessageType::Info, "Updating " + config.sourcemap.sourcemapFile + " with information from plugin");

            try
            {
                auto tw0 = std::chrono::steady_clock::now();
                Luau::FileUtils::writeFileIfModified(sourcemapPath.fsPath(), rootSourceNode->toJson().dump(2));
                auto tw1 = std::chrono::steady_clock::now();
                workspaceFolder->client->sendLogMessage(
                    lsp::MessageType::Info, "[Hydrate] sourcemap write took " +
                                                std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(tw1 - tw0).count()) + "ms");
            }
            catch (const std::exception& e)
            {
                std::cerr << "Failed to write sourcemap file: " << e.what() << '\n';
            }
        }
    }

    auto t3 = std::chrono::steady_clock::now();
    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info,
        "[Hydrate] total hydrate took " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t0).count()) + "ms");

    return didUpdateSourcemap;
}

void RobloxPlatform::onStudioPluginFullChange(const json& dataModel, bool isOverlay)
{
    auto t0 = std::chrono::steady_clock::now();
    workspaceFolder->client->sendLogMessage(
        lsp::MessageType::Info, "[PluginSync] received full change (overlay=" + std::string(isOverlay ? "true" : "false") + ")");

    pluginNodeAllocator.clear();
    auto t1 = std::chrono::steady_clock::now();
    setPluginInfo(PluginNode::fromJson(dataModel, pluginNodeAllocator));
    auto t2 = std::chrono::steady_clock::now();
    pluginInfoIsOverlay = isOverlay;

    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info,
        "[PluginSync] JSON->PluginNode parse took " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()) + "ms");

    hydrateSourcemapWithPluginInfo();
    auto t3 = std::chrono::steady_clock::now();

    // Rebuild the path maps from scratch: hydration may have pruned nodes, and writePathsToMap
    // only overwrites entries for nodes still in the tree. A stale entry pointing at a pruned
    // node would let later type checks reach its (freed) cached sourcemap types
    rebuildPathMaps();
    auto t4 = std::chrono::steady_clock::now();
    updateSourcemapTypes();
    executorBytecodeTypesDirty = false;
    executorHierarchyTypesDirty = false;
    auto t5 = std::chrono::steady_clock::now();

    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info,
        "[PluginSync] rebuildPathMaps=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t4 - t3).count()) +
            "ms, updateTypes=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t5 - t4).count()) +
            "ms, total=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t5 - t0).count()) + "ms");
}

// --- external provider integration (begin) ---
void RobloxPlatform::onDmReaderFullChange(PluginNode* root, Luau::TypedAllocator<PluginNode>&& alloc)
{
    auto t0 = std::chrono::steady_clock::now();
    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[External] received full change from internal dm reader");

    pluginNodeAllocator.clear(); // TypedAllocator move assignment defaults and leaks LHS without this
    pluginNodeAllocator = std::move(alloc);
    setPluginInfo(root);
    pluginInfoIsOverlay = true;

    // Create DataModel root if no sourcemap exists
    if (!rootSourceNode)
        rootSourceNode = sourceNodeAllocator.allocate(SourceNode("game", "DataModel", {}, {}));

    SourceNode* dataModelRoot = rootSourceNode;
    Luau::TypedAllocator<SourceNode>* allocator = &pluginSourceNodeAllocator;
    if (rootSourceNode->className == "DataModel")
    {
        clearPluginManagedNodesFromSourcemap(rootSourceNode);
        pluginSourceNodeAllocator.clear();
    }
    else
    {
        clearLiveDataModel();
        liveDataModelRoot = liveDataModelAllocator.allocate(SourceNode("game", "DataModel", {}, {}));
        dataModelRoot = liveDataModelRoot;
        allocator = &liveDataModelAllocator;
    }

    auto t1 = std::chrono::steady_clock::now();
    // Hydrate with external provider data (uses separate allocator to prevent leaks on frequent updates)
    if (pluginInfo)
        mutateSourceNodeWithPluginInfo(dataModelRoot, pluginInfo, *allocator);
    auto t2 = std::chrono::steady_clock::now();

    rebuildPathMaps();
    auto t3 = std::chrono::steady_clock::now();
    updateSourcemapTypes(/* skipDiagnostics */ true);
    auto t4 = std::chrono::steady_clock::now();

    workspaceFolder->client->sendLogMessage(
        lsp::MessageType::Info, "[External] hydrate=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()) +
                                    "ms, rebuildPaths=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t2).count()) +
                                    "ms, updateTypes=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t4 - t3).count()) +
                                    "ms, total=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t4 - t0).count()) + "ms");
}
// --- external provider integration (end) ---

void RobloxPlatform::onStudioPluginClear()
{
    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "received clear from studio plugin");

    // TODO: properly handle multi-workspace setup
    pluginNodeAllocator.clear();
    setPluginInfo(nullptr);
    executorBytecodeTypesDirty = false;
    executorHierarchyTypesDirty = false;
    executorNodesByDebugId.clear();
    clearLiveDataModel();

    if (rootSourceNode)
    {
        clearPluginManagedNodesFromSourcemap(rootSourceNode);
        rebuildPathMaps();
        updateSourcemapTypes();
    }
}

// --- executor bytecode processing (begin) ---
static std::vector<uint8_t> base64Decode(const std::string& encoded)
{
    static const unsigned char kDecodingTable[] = {64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 62, 64, 64, 64, 63, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 64, 64,
        64, 64, 64, 64, 64, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 64, 64, 64, 64, 64, 64, 26,
        27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64};

    size_t inLen = encoded.size();
    if (inLen % 4 != 0)
        return {};

    size_t outLen = inLen / 4 * 3;
    if (inLen >= 1 && encoded[inLen - 1] == '=')
        outLen--;
    if (inLen >= 2 && encoded[inLen - 2] == '=')
        outLen--;

    std::vector<uint8_t> out(outLen);
    size_t j = 0;
    for (size_t i = 0; i < inLen;)
    {
        uint32_t a = encoded[i] == '=' ? 0 : kDecodingTable[(unsigned char)encoded[i]];
        i++;
        uint32_t b = encoded[i] == '=' ? 0 : kDecodingTable[(unsigned char)encoded[i]];
        i++;
        uint32_t c = encoded[i] == '=' ? 0 : kDecodingTable[(unsigned char)encoded[i]];
        i++;
        uint32_t d = encoded[i] == '=' ? 0 : kDecodingTable[(unsigned char)encoded[i]];
        i++;
        uint32_t triple = (a << 18) | (b << 12) | (c << 6) | d;
        if (j < outLen)
            out[j++] = (triple >> 16) & 0xFF;
        if (j < outLen)
            out[j++] = (triple >> 8) & 0xFF;
        if (j < outLen)
            out[j++] = triple & 0xFF;
    }
    return out;
}

static void processExecutorBytecodes(json& node, const std::string& stubDir)
{
    // Process bytecode for ModuleScripts
    if (node.contains("Bytecode") && node["Bytecode"].is_string())
    {
        std::string b64 = node["Bytecode"].get<std::string>();
        auto bytes = base64Decode(b64);
        if (!bytes.empty())
        {
            std::string name = node.value("Name", "Unknown");
            // Prefer the executor's stable instance identity when available.
            std::string identity = node.value("DebugId", name + std::to_string(bytes.size()));
            std::uintptr_t pseudoAddr = std::hash<std::string>{}(identity);
            std::string stubPath = stub::process_module_script(bytes, name, pseudoAddr, stubDir);
            if (!stubPath.empty())
            {
                if (!node.contains("FilePaths"))
                    node["FilePaths"] = json::array();
                node["FilePaths"].push_back(stubPath);
            }
        }
        node.erase("Bytecode");
    }

    // Recurse into children
    if (node.contains("Children") && node["Children"].is_array())
    {
        for (auto& child : node["Children"])
            processExecutorBytecodes(child, stubDir);
    }
}
// --- executor bytecode processing (end) ---

bool RobloxPlatform::handleNotification(const std::string& method, std::optional<json> params)
{
    if (method == "$/remoteTypes/cacheReady")
    {
        auto& value = JSON_REQUIRED_PARAMS(params, "$/remoteTypes/cacheReady");
        if (value.contains("id") && value.contains("path"))
        {
            const std::string id = value["id"].get<std::string>();
            const std::string path = value["path"].get<std::string>();
            const auto moduleName = fileResolver->getModuleName(Uri::file(path));
            remoteTypeModules[id] = moduleName;
            fileResolver->clearConfigCache();
            workspaceFolder->frontend.parse(moduleName);
            workspaceFolder->checkSimple(moduleName, nullptr);
            workspaceFolder->checkStrict(moduleName, nullptr, true);
            for (bool forAutocomplete : {false, true})
                if (auto module = workspaceFolder->getModule(moduleName, forAutocomplete))
                {
                    MarkRemoteFunctionsChecked visitor;
                    visitor.traverse(module->returnType);
                }
            for (const auto& [name, _] : workspaceFolder->frontend.sourceNodes)
                if (name != moduleName)
                    workspaceFolder->frontend.markDirty(name);
            workspaceFolder->client->refreshWorkspaceDiagnostics();
        }
        return true;
    }
    else if (method == "$/remoteTypes/activate")
    {
        auto& value = JSON_REQUIRED_PARAMS(params, "$/remoteTypes/activate");
        if (value.contains("id"))
            activateRemoteType(value["id"].get<std::string>());
        return true;
    }
    else if (method == "$/remoteTypes/expire")
    {
        auto& value = JSON_REQUIRED_PARAMS(params, "$/remoteTypes/expire");
        if (value.contains("id"))
        {
            const std::string id = value["id"].get<std::string>();
            remoteTypeModules.erase(id);
            requestedRemoteTypes.erase(id);
        }
        return true;
    }
    else if (method == "$/remoteTypes/refresh")
    {
        remoteTypeModules.clear();
        requestedRemoteTypes.clear();
        for (const auto& [name, _] : workspaceFolder->frontend.sourceNodes)
            workspaceFolder->frontend.markDirty(name);
        workspaceFolder->client->refreshWorkspaceDiagnostics();
        return true;
    }
    else if (method == "$/roblox/updateSourcemap")
    {
        workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Received $/roblox/updateSourcemap custom notification");
        if (params && params->is_object() && params->contains("path"))
        {
            std::string filePath = (*params)["path"].get<std::string>();
            workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Updating sourcemap directly from path: " + filePath);
            if (Luau::FileUtils::exists(filePath))
            {
                if (auto sourceMapContents = Luau::FileUtils::readFile(filePath))
                {
                    updateSourceMapFromContents(sourceMapContents.value());
                    return true;
                }
            }
        }
        updateSourceMap();
        return true;
    }
    else if (method == "$/plugin/full")
    {
        onStudioPluginFullChange(JSON_REQUIRED_PARAMS(params, "$/plugin/full"));
        return true;
    }
    else if (method == "$/executor/full")
    {
        auto t0 = std::chrono::steady_clock::now();
        auto& p = JSON_REQUIRED_PARAMS(params, "$/executor/full");

        // Extract stubsDir and tree
        std::string stubsDir;
        json tree;
        if (p.contains("stubsDir") && p.contains("tree"))
        {
            stubsDir = p["stubsDir"].get<std::string>();
            tree = p["tree"];
        }
        else
        {
            tree = p; // Fallback: entire params is the tree
        }

        auto t1 = std::chrono::steady_clock::now();
        // Process bytecodes (generate stubs from base64 bytecode)
        if (!stubsDir.empty())
            processExecutorBytecodes(tree, stubsDir);
        auto t2 = std::chrono::steady_clock::now();

        workspaceFolder->client->sendLogMessage(
            lsp::MessageType::Info, "[ExecutorSync] bytecode processing took " +
                                        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()) + "ms");

        onStudioPluginFullChange(tree, true);
        auto t3 = std::chrono::steady_clock::now();
        workspaceFolder->client->sendLogMessage(
            lsp::MessageType::Info, "[ExecutorSync] total $/executor/full took " +
                                        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t0).count()) + "ms");
        return true;
    }
    else if (method == "$/executor/update")
    {
        auto& p = JSON_REQUIRED_PARAMS(params, "$/executor/update");
        if (!rootSourceNode || !p.contains("diffs") || !p["diffs"].is_array())
            return true;

        size_t changed = 0;
        for (const auto& diff : p["diffs"])
        {
            if (!diff.is_object() || !diff.contains("type") || !diff["type"].is_string())
                continue;

            const std::string type = diff["type"].get<std::string>();
            if (type == "add" && diff.contains("parentDebugId") && diff["parentDebugId"].is_string() && diff.contains("info") &&
                diff["info"].is_object())
            {
                const std::string debugId = diff["info"].value("debugId", "");
                if (!debugId.empty() && executorNodesByDebugId.count(debugId) > 0)
                    continue;
                auto parent = executorNodesByDebugId.find(diff["parentDebugId"].get<std::string>());
                if (parent != executorNodesByDebugId.end() && createExecutorSubtree(diff["info"], parent->second))
                    changed++;
            }
            else if (type == "remove" && diff.contains("debugId") && diff["debugId"].is_string())
            {
                auto existing = executorNodesByDebugId.find(diff["debugId"].get<std::string>());
                if (existing == executorNodesByDebugId.end() || !existing->second->parent)
                    continue;
                SourceNode* node = existing->second;
                SourceNode* parent = const_cast<SourceNode*>(node->parent);
                eraseExecutorSubtree(node);
                parent->children.erase(std::remove(parent->children.begin(), parent->children.end(), node), parent->children.end());
                changed++;
            }
        }

        size_t expanded = 0;
        if (p.contains("expanded") && p["expanded"].is_array())
        {
            for (const auto& debugId : p["expanded"])
            {
                if (!debugId.is_string())
                    continue;
                auto node = executorNodesByDebugId.find(debugId.get<std::string>());
                if (node != executorNodesByDebugId.end())
                {
                    node->second->childrenComplete = true;
                    expanded++;
                }
            }
        }

        if (changed > 0)
            executorHierarchyTypesDirty = true;
        if (p.value("complete", true) && executorHierarchyTypesDirty)
        {
            updateSourcemapTypes(/* skipDiagnostics */ true);
            executorHierarchyTypesDirty = false;
        }
        workspaceFolder->client->sendLogMessage(
            lsp::MessageType::Info, "[ExecutorSync] incrementally applied " + std::to_string(changed) + " hierarchy changes and completed " +
                                        std::to_string(expanded) + " lazy nodes");
        return true;
    }
    else if (method == "$/executor/bytecode")
    {
        auto& p = JSON_REQUIRED_PARAMS(params, "$/executor/bytecode");
        SourceNode* dataModelRoot = getDataModelSourceRoot();
        if (!dataModelRoot || !p.contains("modules") || !p["modules"].is_array() || !p.contains("stubsDir") || !p["stubsDir"].is_string())
            return true;

        const std::string stubsDir = p["stubsDir"].get<std::string>();
        size_t updated = 0;
        for (auto module : p["modules"])
        {
            if (!module.is_object() || !module.contains("path") || !module["path"].is_array() || !module.contains("bytecode") ||
                !module["bytecode"].is_string() || !module.contains("name") || !module["name"].is_string())
                continue;

            SourceNode* sourceNode = dataModelRoot;
            bool validPath = true;
            for (const auto& segment : module["path"])
            {
                if (!segment.is_string())
                {
                    validPath = false;
                    break;
                }
                auto child = sourceNode->findChild(segment.get<std::string>());
                if (!child)
                {
                    validPath = false;
                    break;
                }
                sourceNode = *child;
            }
            if (!validPath)
                continue;

            json bytecodeNode = {
                {"Name", module["name"]},
                {"DebugId", module.value("debugId", "")},
                {"Bytecode", module["bytecode"]},
            };
            processExecutorBytecodes(bytecodeNode, stubsDir);
            if (!bytecodeNode.contains("FilePaths") || !bytecodeNode["FilePaths"].is_array())
                continue;

            std::vector<std::string> filePaths;
            for (const auto& filePath : bytecodeNode["FilePaths"])
            {
                if (filePath.is_string())
                    filePaths.emplace_back(Luau::FileUtils::normalizePath(resolvePath(filePath.get<std::string>())));
            }
            if (!filePaths.empty() && sourceNode->filePaths != filePaths)
            {
                sourceNode->clearCachedTypes();
                sourceNode->filePaths = std::move(filePaths);
                updated++;
            }
        }

        if (updated > 0)
            executorBytecodeTypesDirty = true;

        if (p.value("complete", true) && executorBytecodeTypesDirty)
        {
            rebuildPathMaps();
            updateSourcemapTypes(/* skipDiagnostics */ true);
            executorBytecodeTypesDirty = false;
        }
        workspaceFolder->client->sendLogMessage(
            lsp::MessageType::Info, "[ExecutorSync] lazily loaded bytecode for " + std::to_string(updated) + " ModuleScripts");
        return true;
    }
    else if (method == "$/plugin/clear")
    {
        onStudioPluginClear();
        return true;
    }
    // --- external provider integration (begin) ---
    else if (method == "$/roblox/applyPendingPluginData")
    {
        std::optional<PendingPluginData> data;
        {
            std::lock_guard<std::mutex> lock(pendingPluginMutex);
            data = std::move(pendingPluginData);
            pendingPluginData = std::nullopt;
        }
        if (data)
        {
            onDmReaderFullChange(data->root, std::move(data->allocator));
        }
        return true;
    }
    else if (method == "$/roblox/attachProcess")
    {
#ifdef _WIN32
        if (params && params->contains("pid"))
        {
            RobloxProcessInfo info;
            info.pid = (*params)["pid"].get<int>();
            if (params->contains("versionHash"))
                info.versionHash = (*params)["versionHash"].get<std::string>();
            if (params->contains("stubsDir"))
                info.stubsDir = (*params)["stubsDir"].get<std::string>();

            EmbeddedDmReader::startPolling(workspaceFolder, info);
        }
#endif
        return true;
    }
    // --- external provider integration (end) ---

    return false;
}
