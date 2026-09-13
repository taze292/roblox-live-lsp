#include "doctest.h"
#include "LSP/LanguageServer.hpp"
#include "Protocol/Lifecycle.hpp"
#include "TestClient.h"
#include "Platform/RobloxPlatform.hpp"

TEST_SUITE_BEGIN("LanguageServer");

LUAU_FASTFLAG(DebugLuauTimeTracing)

TEST_CASE("language_server_handles_fflags_in_initialization_options")
{
    TestClient client;
    LanguageServer server(&client, std::nullopt);

    InitializationOptions initializationOptions{};
    initializationOptions.fflags.insert_or_assign("DebugLuauTimeTracing", "True");

    lsp::InitializeParams params;
    params.initializationOptions = initializationOptions;
    server.onRequest(0, "initialize", params);

    CHECK_EQ(FFlag::DebugLuauTimeTracing.value, true);

    server.shutdown();

    // NOTE: Setting FFlags can virally affect other tests! We must reset here
    FFlag::DebugLuauTimeTracing.value = false;
}

TEST_CASE("live notifications initialize the platform before the first document opens")
{
    TestClient client;
    LanguageServer server(&client, std::nullopt);
    const auto workspaceUri = Uri::file("project");
    lsp::InitializeParams params;
    params.workspaceFolders = std::vector<lsp::WorkspaceFolder>{{workspaceUri, "project"}};
    server.onRequest(0, "initialize", params);
    server.onNotification("initialized", lsp::InitializedParams{});
    server.onNotification("$/roblox/moduleSourceProvider", json{{"enabled", true}});
    auto workspace = server.findWorkspace(workspaceUri, false);
    REQUIRE(workspace->isReady);
    auto platform = dynamic_cast<RobloxPlatform*>(workspace->platform.get());
    REQUIRE(platform);
    CHECK(platform->decompileModules);
    server.onNotification("$/executor/full", json{{"tree", {{"Name", "game"}, {"ClassName", "DataModel"}}}});
    CHECK(platform->getDataModelTree().has_value());
    server.shutdown();
}

TEST_CASE("language_server_lazily_initializes_workspace_folders")
{
    TestClient client;
    LanguageServer server(&client, std::nullopt);

    // Indexing throws errors as the workspace doesn't exist
    client.globalConfig.index.enabled = false;

    auto workspaceUri = Uri::file("project");

    lsp::InitializeParams initializeParams;
    std::vector<lsp::WorkspaceFolder> workspaceFolders;
    workspaceFolders.emplace_back(lsp::WorkspaceFolder{workspaceUri, "project"});
    initializeParams.workspaceFolders = workspaceFolders;

    server.onRequest(0, "initialize", initializeParams);
    server.onNotification("initialized", std::make_optional(lsp::InitializedParams{}));

    auto uri = workspaceUri.resolvePath("example.luau");
    auto workspaceFolder = server.findWorkspace(uri, /* shouldInitialize= */ false);

    REQUIRE(workspaceFolder);
    CHECK_FALSE(workspaceFolder->isNullWorkspace());
    CHECK_FALSE(workspaceFolder->isReady);

    lsp::DidOpenTextDocumentParams openParams;
    openParams.textDocument = {uri, "luau", 0, "print()"};
    server.onNotification("textDocument/didOpen", std::make_optional(openParams));

    CHECK(workspaceFolder->isReady);

    server.shutdown();
}

TEST_CASE("language_server_routes_untitled_documents_to_the_project_workspace")
{
    TestClient client;
    LanguageServer server(&client, std::nullopt);

    auto workspaceUri = Uri::file("project");
    lsp::InitializeParams initializeParams;
    initializeParams.workspaceFolders = std::vector<lsp::WorkspaceFolder>{{workspaceUri, "project"}};
    server.onRequest(0, "initialize", initializeParams);

    auto projectWorkspace = server.findWorkspace(workspaceUri, /* shouldInitialize= */ false);
    auto untitledWorkspace = server.findWorkspace(Uri::parse("untitled:Untitled-1"), /* shouldInitialize= */ false);

    CHECK_EQ(untitledWorkspace, projectWorkspace);
    CHECK_FALSE(untitledWorkspace->isNullWorkspace());

    server.shutdown();
}

TEST_CASE("language_server_can_process_string_ids")
{
    TestClient client;
    LanguageServer server(&client, std::nullopt);

    auto workspaceUri = Uri::file("project");
    lsp::InitializeParams initializeParams;
    std::vector<lsp::WorkspaceFolder> workspaceFolders;
    workspaceFolders.emplace_back(lsp::WorkspaceFolder{workspaceUri, "project"});
    initializeParams.workspaceFolders = workspaceFolders;

    server.handleMessage(json_rpc::JsonRpcMessage{"0", "initialize", initializeParams});
    server.shutdown();

    REQUIRE(client.errorQueue.empty());
}

TEST_SUITE_END();
