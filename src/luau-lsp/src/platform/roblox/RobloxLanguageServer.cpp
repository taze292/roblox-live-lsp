#include <Platform/RobloxPlatform.hpp>

#include "LuauFileUtils.hpp"
#include "Luau/TimeTrace.h"

#include <LSP/Workspace.hpp>

static const char* kSourcemapWatchingRegistrationId = "sourcemapWatching";

#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#endif

static std::string expandEnvironmentVariables(const std::string& path)
{
#ifdef _WIN32
    char buffer[MAX_PATH];
    DWORD result = ExpandEnvironmentStringsA(path.c_str(), buffer, MAX_PATH);
    if (result > 0 && result <= MAX_PATH)
    {
        return std::string(buffer);
    }
#endif
    return path;
}

static bool isAbsolutePath(const std::string& path)
{
    if (path.length() >= 2 && path[1] == ':')
        return true;
    if (path.length() >= 1 && (path[0] == '/' || path[0] == '\\'))
        return true;
    return false;
}

void RobloxPlatform::onDidChangeWatchedFiles(const lsp::FileEvent& change)
{
    auto config = workspaceFolder->client->getConfiguration(workspaceFolder->rootUri);
    std::string sourcemapFileName = config.sourcemap.sourcemapFile;

    // Split sourcemapFileName by comma or semicolon
    std::vector<std::string> sourcemapFiles;
    std::string current;
    for (char c : sourcemapFileName)
    {
        if (c == ',' || c == ';')
        {
            if (!current.empty())
            {
                sourcemapFiles.push_back(current);
                current.clear();
            }
        }
        else
        {
            current.push_back(c);
        }
    }
    if (!current.empty())
        sourcemapFiles.push_back(current);

    bool matched = false;
    for (const auto& file : sourcemapFiles)
    {
        std::string expanded = expandEnvironmentVariables(file);
        auto sourcemapPath = isAbsolutePath(expanded) ? Uri::file(expanded) : workspaceFolder->rootUri.resolvePath(expanded);
        if (change.uri.fsPath() == sourcemapPath.fsPath())
        {
            matched = true;
            workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Watched file change matched sourcemap: " + sourcemapPath.fsPath());
            break;
        }
    }

    // Flag sourcemap changes
    if (matched)
    {
        workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "Registering sourcemap changed for workspace " + workspaceFolder->name);
        updateSourceMap();
    }
}

void RobloxPlatform::setupWithConfiguration(const ClientConfiguration& config)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::setupWithConfiguration", "LSP");
    auto client = workspaceFolder->client;
    remoteTypesEnabled = config.remoteTypes.enabled;
    if (instanceCollectionTypesEnabled != config.completion.inferInstanceCollections)
    {
        instanceCollectionTypesEnabled = config.completion.inferInstanceCollections;
        if (rootSourceNode)
            updateSourcemapTypes(true);
    }

    if (config.sourcemap.enabled)
    {
        std::string sourcemapFileName = config.sourcemap.sourcemapFile;

        client->sendTrace("workspace: sourcemap enabled");
        if (!workspaceFolder->isNullWorkspace() && !updateSourceMap())
        {
            client->sendLogMessage(lsp::MessageType::Warning, "Failed to load " + sourcemapFileName + " for workspace '" + workspaceFolder->name +
                                                                   "'. DataModel info will be provided by the Studio Plugin, external provider, or executor if configured");
        }

        if (client->capabilities.workspace && client->capabilities.workspace->didChangeWatchedFiles &&
            client->capabilities.workspace->didChangeWatchedFiles->dynamicRegistration)
        {
            client->sendLogMessage(lsp::MessageType::Info, "registering didChangedWatchedFiles capability");

            // Unregister previous watching if it exists
            client->unregisterCapability(kSourcemapWatchingRegistrationId, "workspace/didChangeWatchedFiles");

            // Split sourcemapFileName by comma or semicolon
            std::vector<std::string> sourcemapFiles;
            std::string current;
            for (char c : sourcemapFileName)
            {
                if (c == ',' || c == ';')
                {
                    if (!current.empty())
                    {
                        sourcemapFiles.push_back(current);
                        current.clear();
                    }
                }
                else
                {
                    current.push_back(c);
                }
            }
            if (!current.empty())
                sourcemapFiles.push_back(current);

            std::vector<lsp::FileSystemWatcher> watchers{};
            for (const auto& file : sourcemapFiles)
            {
                std::string expanded = expandEnvironmentVariables(file);
                if (isAbsolutePath(expanded))
                {
                    watchers.push_back(lsp::FileSystemWatcher{expanded});
                }
                else
                {
                    watchers.push_back(lsp::FileSystemWatcher{"**/" + expanded});
                }
            }

            client->registerCapability(
                kSourcemapWatchingRegistrationId, "workspace/didChangeWatchedFiles", lsp::DidChangeWatchedFilesRegistrationOptions{watchers});
        }
        else
        {
            client->sendLogMessage(lsp::MessageType::Warning,
                "client does not allow didChangeWatchedFiles registration - automatic updating on sourcemap changes disabled");
        }
    }
    else
    {
        client->unregisterCapability(kSourcemapWatchingRegistrationId, "workspace/didChangeWatchedFiles");
        client->sendLogMessage(lsp::MessageType::Info, "sourcemap is disabled - automatic updating on sourcemap changes disabled");
    }
}
