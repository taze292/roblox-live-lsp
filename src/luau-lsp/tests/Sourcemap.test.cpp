#include "doctest.h"
#include "Fixture.h"
#include "LSP/Completion.hpp"

#include "RobloxTestConstants.h"
#include "Platform/RobloxPlatform.hpp"
#include "Protocol/Workspace.hpp"
#include "LuauFileUtils.hpp"

LUAU_FASTFLAG(LuauCheckReadTyWhenRelatingExtern)

TEST_SUITE_BEGIN("SourcemapTests");

TEST_CASE("getScriptFilePath")
{
    SourceNode node("test", "ModuleScript", {"test.lua"}, {});
    CHECK_EQ(node.getScriptFilePath(), "test.lua");
}

TEST_CASE("getScriptFilePath returns json file if node is populated by JSON")
{
    SourceNode node("test", "ModuleScript", {"test.json"}, {});
    CHECK_EQ(node.getScriptFilePath(), "test.json");
}

TEST_CASE("getScriptFilePath returns toml file if node is populated by TOML")
{
    SourceNode node("test", "ModuleScript", {"test.toml"}, {});
    CHECK_EQ(node.getScriptFilePath(), "test.toml");
}

TEST_CASE("getScriptFilePath doesn't pick .meta.json")
{
    SourceNode node("init", "ModuleScript", {"init.meta.json", "init.lua"}, {});
    CHECK_EQ(node.getScriptFilePath(), "init.lua");
}

TEST_CASE_FIXTURE(Fixture, "can_access_children_via_dot_properties")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game.TemplateR15
        local head = template.Head
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
    CHECK(Luau::toString(requireType("head")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "can_access_children_via_find_first_child")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("TemplateR15")
        local head = template.Head
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
    CHECK(Luau::toString(requireType("head")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "find_first_child_handles_unknown_child")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("Unknown")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}

TEST_CASE_FIXTURE(Fixture, "find_first_child_works_without_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("Unknown")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}


TEST_CASE_FIXTURE(Fixture, "find_first_child_supports_recursive_parameter_with_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("Head", true)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "find_first_child_performs_bfs_and_picks_closest_matching_child_first")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "Long",
                        "className": "Folder",
                        "children": [
                            {
                                "name": "Short",
                                "className": "Folder",
                                "children": [
                                    {"name": "Head", "className": "Folder"}
                                ]
                            }
                        ]
                    },
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("Head", true)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "find_first_child_still_supports_recursive_parameter_without_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("Unknown", true)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}


TEST_CASE_FIXTURE(Fixture, "find_first_child_finds_direct_child_when_searching_recursively")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:FindFirstChild("TemplateR15", true)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "can_access_children_via_wait_for_child")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:WaitForChild("TemplateR15")
        local head = template.Head
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
    CHECK(Luau::toString(requireType("head")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "wait_for_child_handles_unknown_child")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:WaitForChild("UnknownChild")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance");
}

TEST_CASE_FIXTURE(Fixture, "wait_for_child_still_supports_timeout_parameter_with_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:WaitForChild("UnknownChild", 10)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}

TEST_CASE_FIXTURE(Fixture, "wait_for_child_still_supports_timeout_parameter_without_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    auto result = check(R"(
        --!strict
        local template = game:WaitForChild("TemplateR15", 10)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}

TEST_CASE_FIXTURE(Fixture, "wait_for_child_finds_direct_child_with_timeout_parameter")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local template = game:WaitForChild("TemplateR15", 10)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "can_access_ancestor_via_find_first_ancestor")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {
                                "name": "Head",
                                "className": "Part",
                                "children": [{ "name": "Attachment", "className": "Part" }]
                            }
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local head = game.TemplateR15.Head.Attachment
        local template = head:FindFirstAncestor("TemplateR15")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("head")) == "Part");
    CHECK(Luau::toString(requireType("template")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "find_first_ancestor_handles_unknown_ancestor")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "TemplateR15",
                        "className": "Part",
                        "children": [
                            {"name": "Head", "className": "Part"}
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local head = game.TemplateR15.Head
        local random = head:FindFirstAncestor("Unknown")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("head")) == "Part");
    CHECK(Luau::toString(requireType("random")) == "Instance?");
}

TEST_CASE_FIXTURE(Fixture, "find_first_ancestor_works_without_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    auto result = check(R"(
        --!strict
        local template = game:FindFirstAncestor("Unknown")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("template")) == "Instance?");
}

TEST_CASE_FIXTURE(Fixture, "relative_and_absolute_types_are_consistent")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
            {
                "name": "Game",
                "className": "DataModel",
                "children": [
                    {
                        "name": "ReplicatedStorage",
                        "className": "ReplicatedStorage",
                        "children": [
                            {
                                "name": "Shared",
                                "className": "Part",
                                "children": [{"name": "Part", "className": "Part"}, {"name": "Script", "className": "Instance"}]
                            }
                        ]
                    }
                ]
            }
        )");

    auto result = check(R"(
        --!strict
        local script: typeof(game.ReplicatedStorage.Shared.Script) -- mimic script
        local absolutePart = game:GetService("ReplicatedStorage"):FindFirstChild("Shared"):FindFirstChild("Part")
        local relativePart = script.Parent.Part
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);

    auto absoluteTy = requireType("absolutePart");
    auto relativeTy = requireType("relativePart");
    CHECK(Luau::toString(absoluteTy) == "Part");
    CHECK(Luau::toString(relativeTy) == "Part");
    CHECK((absoluteTy == relativeTy));
}

TEST_CASE_FIXTURE(Fixture, "get_virtual_module_name_from_real_path")
{
#ifdef _WIN32
    workspace.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    loadSourcemap(R"(
        {
            "name": "Game",
            "className": "DataModel",
            "children": [{"name": "MainScript", "className": "ModuleScript", "filePaths": ["Foo\\Test.luau"]}]
        }
    )");
#else
    workspace.rootUri = Uri::parse("file:///home/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///home/project");
    loadSourcemap(R"(
        {
            "name": "Game",
            "className": "DataModel",
            "children": [{"name": "MainScript", "className": "ModuleScript", "filePaths": ["Foo/Test.luau"]}]
        }
    )");
#endif

    auto uri = workspace.rootUri.resolvePath("Foo/Test.luau");

    CHECK_EQ(workspace.fileResolver.getModuleName(uri), "game/MainScript");
}

TEST_CASE_FIXTURE(Fixture, "get_real_path_from_virtual_name")
{
#ifdef _WIN32
    workspace.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    loadSourcemap(R"(
        {
            "name": "Game",
            "className": "DataModel",
            "children": [{"name": "MainScript", "className": "ModuleScript", "filePaths": ["Foo\\Test.luau"]}]
        }
    )");
#else
    workspace.rootUri = Uri::parse("file:///random/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///random/project");
    loadSourcemap(R"(
        {
            "name": "Game",
            "className": "DataModel",
            "children": [{"name": "MainScript", "className": "ModuleScript", "filePaths": ["Foo/Test.luau"]}]
        }
    )");
#endif

    CHECK_EQ(workspace.platform->resolveToRealPath("game/MainScript"), workspace.rootUri.resolvePath("Foo/Test.luau"));
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_path_is_normalised_to_match_root_uri_subchild_with_lower_case_drive_letter")
{
#ifdef _WIN32
    workspace.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    loadSourcemap(R"(
        {
            "name": "RootNode",
            "className": "ModuleScript",
            "filePaths": ["Packages\\_Index\\example_package\\Test.luau"]
        }
    )");
#else
    workspace.rootUri = Uri::parse("file:///random/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///random/project");
    loadSourcemap(R"(
        {
            "name": "RootNode",
            "className": "ModuleScript",
            "filePaths": ["Packages/_Index/example_package/Test.luau"]
        }
    )");
#endif

    auto rootNode = getRootSourceNode();
    auto filePath = rootNode->getScriptFilePath();
    REQUIRE(filePath);

    auto normalisedPath = dynamic_cast<RobloxPlatform*>(workspace.platform.get())->getRealPathFromSourceNode(rootNode);
    REQUIRE(normalisedPath);

    CHECK_EQ(workspace.rootUri.resolvePath(*filePath), normalisedPath);
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_path_matches_ignore_globs")
{
#ifdef _WIN32
    workspace.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///c%3A/Users/Development/project");
    loadSourcemap(R"(
        {
            "name": "RootNode",
            "className": "ModuleScript",
            "filePaths": ["Packages\\_Index\\example_package\\Test.luau"]
        }
    )");
#else
    workspace.rootUri = Uri::parse("file:///home/project");
    workspace.fileResolver.rootUri = Uri::parse("file:///home/project");
    loadSourcemap(R"(
        {
            "name": "RootNode",
            "className": "ModuleScript",
            "filePaths": ["Packages/_Index/example_package/Test.luau"]
        }
    )");
#endif
    client->globalConfig.completion.imports.ignoreGlobs = {"**/_Index/**"};


    auto rootNode = getRootSourceNode();
    auto filePath = dynamic_cast<RobloxPlatform*>(workspace.platform.get())->getRealPathFromSourceNode(rootNode);
    REQUIRE(filePath);

    CHECK(workspace.isIgnoredFileForAutoImports(*filePath));
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_updates_marks_files_as_dirty")
{
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "Workspace",
                    "className": "Workspace",
                    "children": [{ "name": "Part", "className": "Part" }]
                }
            ]
        }
    )");

    auto document = newDocument("foo.luau", R"(
        local part = game.Workspace.Part
    )");

    lsp::HoverParams params;
    params.textDocument = {document};
    params.position = lsp::Position{1, 16};
    auto hover = workspace.hover(params, nullptr);

    REQUIRE(hover);
    CHECK_EQ(hover->contents.value, codeBlock("luau", "local part: Part"));

    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "Workspace",
                    "className": "Workspace",
                    "children": [{ "name": "Part2", "className": "Part" }]
                }
            ]
        }
    )");

    auto hover2 = workspace.hover(params, nullptr);
    REQUIRE(hover2);
    if (FFlag::LuauSolverV2)
        CHECK_EQ(hover2->contents.value, codeBlock("luau", "local part: any"));
    else
        CHECK_EQ(hover2->contents.value, codeBlock("luau", "local part: *error-type*"));
}

TEST_CASE_FIXTURE(Fixture, "can_modify_the_parent_of_types_in_strict_mode")
{
    ENABLE_NEW_SOLVER();

    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "Workspace",
                    "className": "Workspace",
                    "children": [{ "name": "Part", "className": "Part" }]
                }
            ]
        }
    )");

    auto result = check(R"(
        --!strict
        local part = game.Workspace.Part
        part.Parent = Instance.new("TextLabel")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
}

TEST_CASE_FIXTURE(Fixture, "child_properties_of_services_are_cleared_when_the_service_is_removed_from_sourcemap")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "children": [{ "name": "Part", "className": "Part" }]
                }
            ]
        }
    )");

    auto source = R"(
        --!strict
        local ReplicatedStorage = game:GetService("ReplicatedStorage")
        print(ReplicatedStorage.Part)
    )";

    auto result = check(source);

    LUAU_LSP_REQUIRE_NO_ERRORS(result);

    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": []
        }
    )");

    auto result2 = check(source);

    REQUIRE_EQ(result2.errors.size(), 1);
    CHECK_EQ(Luau::get<Luau::UnknownProperty>(result2.errors[0])->key, "Part");
}

TEST_CASE_FIXTURE(Fixture, "child_properties_of_game_are_cleared_when_an_invalid_sourcemap_is_given")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "Part",
                    "className": "Part"
                }
            ]
        }
    )");

    auto source = R"(
        --!strict
        print(game.Part)
    )";

    auto result = check(source);

    LUAU_LSP_REQUIRE_NO_ERRORS(result);

    loadSourcemap("");

    auto result2 = check(source);

    REQUIRE_EQ(result2.errors.size(), 1);
    CHECK_EQ(Luau::get<Luau::UnknownProperty>(result2.errors[0])->key, "Part");
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_update_uses_plugin_info_if_sourcemap_file_is_missing")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    client->globalConfig.sourcemap.enabled = true;

    // Verify that no sourcemap file exists - this ensures we're testing the fallback behavior
    auto config = client->getConfiguration(workspace.rootUri);
    auto sourcemapPath = workspace.rootUri.resolvePath(config.sourcemap.sourcemapFile);
    REQUIRE_FALSE(Luau::FileUtils::exists(sourcemapPath.fsPath()));

    // Set up plugin info with a Part child
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "TestPart",
                    "ClassName": "Part"
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // Update sourcemap successfully
    REQUIRE(platform->updateSourceMap());

    // Verify the plugin info was used
    REQUIRE(platform->rootSourceNode);
    CHECK_EQ(platform->rootSourceNode->className, "DataModel");

    auto result = check(R"(
        --!strict
        local part = game.TestPart
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("part")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "plugin_info_hydrates_existing_sourcemap_and_marks_nodes_plugin_managed")
{
    // First load a filesystem sourcemap with an existing child
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "filePaths": ["src/ReplicatedStorage.luau"]
                }
            ]
        }
    )");

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform->rootSourceNode);

    // Verify initial state - ReplicatedStorage exists and is NOT plugin managed
    auto rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_FALSE((*rsNode)->pluginManaged);

    // Now apply plugin info that adds a new child
    platform->pluginNodeAllocator.clear();
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ServerStorage",
                    "ClassName": "ServerStorage"
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // Verify that ReplicatedStorage still exists and is still NOT plugin managed
    rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_FALSE((*rsNode)->pluginManaged);

    // Verify that ServerStorage was added and IS plugin managed
    auto ssNode = platform->rootSourceNode->findChild("ServerStorage");
    REQUIRE(ssNode);
    CHECK((*ssNode)->pluginManaged);
    CHECK_EQ((*ssNode)->className, "ServerStorage");
}

TEST_CASE_FIXTURE(Fixture, "plugin_info_creates_datamodel_root_when_no_sourcemap_exists")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // Ensure no sourcemap exists initially
    REQUIRE_FALSE(platform->rootSourceNode);

    // Apply plugin info without any filesystem sourcemap
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Workspace",
                    "ClassName": "Workspace",
                    "Children": [
                        {
                            "Name": "Part",
                            "ClassName": "Part"
                        }
                    ]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    REQUIRE(platform->rootSourceNode);
    CHECK_EQ(platform->rootSourceNode->name, "game");
    CHECK_EQ(platform->rootSourceNode->className, "DataModel");

    // Verify children were created
    auto workspaceNode = platform->rootSourceNode->findChild("Workspace");
    REQUIRE(workspaceNode);
    CHECK((*workspaceNode)->pluginManaged);

    auto partNode = (*workspaceNode)->findChild("Part");
    REQUIRE(partNode);
    CHECK((*partNode)->pluginManaged);
}

TEST_CASE_FIXTURE(Fixture, "plugin_clear_removes_plugin_managed_nodes_only")
{
    // Load a sourcemap with a filesystem-sourced child
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "filePaths": ["src/ReplicatedStorage.luau"]
                }
            ]
        }
    )");

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform->rootSourceNode);

    // Apply plugin info that adds a plugin-managed child
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ServerStorage",
                    "ClassName": "ServerStorage"
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // Verify both children exist
    REQUIRE(platform->rootSourceNode->findChild("ReplicatedStorage"));
    REQUIRE(platform->rootSourceNode->findChild("ServerStorage"));

    // Clear plugin-managed nodes (simulates plugin disconnect)
    platform->onStudioPluginClear();

    // Verify filesystem-sourced child still exists
    auto rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_FALSE((*rsNode)->pluginManaged);

    // Verify plugin-managed child was removed
    CHECK_FALSE(platform->rootSourceNode->findChild("ServerStorage"));
}

TEST_CASE_FIXTURE(Fixture, "plugin_managed_flag_persists_through_sourcemap_reload")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    // Load a sourcemap that includes pluginManaged flags (simulating a previously saved sourcemap)
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "filePaths": ["src/ReplicatedStorage.luau"]
                },
                {
                    "name": "ServerStorage",
                    "className": "ServerStorage",
                    "pluginManaged": true
                }
            ]
        }
    )");

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform->rootSourceNode);

    // Verify ReplicatedStorage is NOT plugin managed
    auto rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_FALSE((*rsNode)->pluginManaged);

    // Verify ServerStorage IS plugin managed (flag persisted from JSON)
    auto ssNode = platform->rootSourceNode->findChild("ServerStorage");
    REQUIRE(ssNode);
    CHECK((*ssNode)->pluginManaged);
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_autogenerate_writes_file_when_plugin_info_applied")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    client->globalConfig.sourcemap.enabled = true;
    client->globalConfig.sourcemap.autogenerate = true;

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // Create a sourcemap file first to establish the root node
    auto sourcemapPath = tempDir.write_child("sourcemap.json", R"({
        "name": "game",
        "className": "DataModel",
        "children": [
            {
                "name": "ReplicatedStorage",
                "className": "ReplicatedStorage",
                "filePaths": ["src/shared/init.luau"]
            }
        ]
    })");

    // Load the sourcemap from file
    platform->updateSourceMap();

    // Apply plugin info with filePaths
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ServerStorage",
                    "ClassName": "ServerStorage",
                    "FilePaths": ["src/server/init.luau"]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // Verify the sourcemap file was updated
    auto updatedContents = Luau::FileUtils::readFile(sourcemapPath);
    REQUIRE(updatedContents);

    auto updatedJson = json::parse(*updatedContents);
    CHECK_EQ(updatedJson["name"], "game");
    CHECK_EQ(updatedJson["className"], "DataModel");

    // Check that both children are in the file
    REQUIRE(updatedJson.contains("children"));
    auto& children = updatedJson["children"];

    bool hasReplicatedStorage = false;
    bool hasServerStorage = false;

    for (const auto& child : children)
    {
        if (child["name"] == "ReplicatedStorage")
        {
            hasReplicatedStorage = true;
            CHECK_EQ(child["className"], "ReplicatedStorage");
        }
        if (child["name"] == "ServerStorage")
        {
            hasServerStorage = true;
            CHECK_EQ(child["className"], "ServerStorage");
            CHECK(child.contains("pluginManaged"));
            CHECK_EQ(child["pluginManaged"], true);
        }
    }

    CHECK(hasReplicatedStorage);
    CHECK(hasServerStorage);
}

TEST_CASE_FIXTURE(Fixture, "plugin_info_updates_file_paths_on_existing_nodes")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    // Load sourcemap with a node that has filePaths
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "filePaths": ["src/shared/init.luau"]
                }
            ]
        }
    )");

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform->rootSourceNode);

    // Verify initial filePaths
    auto rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_EQ((*rsNode)->filePaths.size(), 1);

    // Apply plugin info that updates the filePaths for the same node
    // The condition is: (pluginManaged || !pluginFilePaths.empty()) && filePaths != pluginFilePaths
    // Since plugin has non-empty filePaths, it WILL update them
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ReplicatedStorage",
                    "ClassName": "ReplicatedStorage",
                    "FilePaths": ["src/shared/updated.luau", "src/shared/extra.luau"]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // Verify filePaths were updated
    rsNode = platform->rootSourceNode->findChild("ReplicatedStorage");
    REQUIRE(rsNode);
    CHECK_EQ((*rsNode)->filePaths.size(), 2);
}

TEST_CASE_FIXTURE(Fixture, "source_node_to_json_only_includes_nodes_with_file_paths")
{
    // Create a source node tree with some nodes having filePaths and some without
    Luau::TypedAllocator<SourceNode> allocator;

    auto child1 = allocator.allocate(SourceNode("ModuleA", "ModuleScript", {"src/ModuleA.luau"}, {}));
    auto child2 = allocator.allocate(SourceNode("PartNoFile", "Part", {}, {}));
    auto child3 = allocator.allocate(SourceNode("ModuleB", "ModuleScript", {"src/ModuleB.luau"}, {}));

    auto root = allocator.allocate(SourceNode("game", "DataModel", {}, {child1, child2, child3}));

    auto jsonOutput = root->toJson();

    CHECK_EQ(jsonOutput["name"], "game");
    CHECK_EQ(jsonOutput["className"], "DataModel");
    REQUIRE(jsonOutput.contains("children"));

    // Only nodes with filePaths should be in the output
    auto& children = jsonOutput["children"];
    CHECK_EQ(children.size(), 2);

    bool hasModuleA = false;
    bool hasModuleB = false;
    bool hasPartNoFile = false;

    for (const auto& child : children)
    {
        if (child["name"] == "ModuleA")
            hasModuleA = true;
        if (child["name"] == "ModuleB")
            hasModuleB = true;
        if (child["name"] == "PartNoFile")
            hasPartNoFile = true;
    }

    CHECK(hasModuleA);
    CHECK(hasModuleB);
    CHECK_FALSE(hasPartNoFile);
}

TEST_CASE_FIXTURE(Fixture, "source_node_to_json_includes_plugin_managed_flag")
{
    Luau::TypedAllocator<SourceNode> allocator;

    auto child = allocator.allocate(SourceNode("ServerStorage", "ServerStorage", {"src/server.luau"}, {}));
    child->pluginManaged = true;

    auto root = allocator.allocate(SourceNode("game", "DataModel", {}, {child}));

    auto jsonOutput = root->toJson();

    REQUIRE(jsonOutput.contains("children"));
    auto& children = jsonOutput["children"];
    REQUIRE_EQ(children.size(), 1);

    CHECK(children[0].contains("pluginManaged"));
    CHECK_EQ(children[0]["pluginManaged"], true);
}

TEST_CASE_FIXTURE(Fixture, "on_studio_plugin_full_change_updates_sourcemap")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // Simulate a full plugin change notification
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Workspace",
                    "ClassName": "Workspace",
                    "Children": [
                        {
                            "Name": "SpawnLocation",
                            "ClassName": "SpawnLocation"
                        }
                    ]
                }
            ]
        }
    )");

    platform->onStudioPluginFullChange(pluginData);

    REQUIRE(platform->rootSourceNode);
    CHECK_EQ(platform->rootSourceNode->className, "DataModel");

    auto workspaceNode = platform->rootSourceNode->findChild("Workspace");
    REQUIRE(workspaceNode);
    CHECK((*workspaceNode)->pluginManaged);

    auto spawnNode = (*workspaceNode)->findChild("SpawnLocation");
    REQUIRE(spawnNode);
    CHECK((*spawnNode)->pluginManaged);
}

TEST_CASE_FIXTURE(Fixture, "handle_notification_routes_plugin_full_notification")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "TestService",
                    "ClassName": "TestService"
                }
            ]
        }
    )");

    // Call handleNotification with $/plugin/full method
    bool handled = platform->handleNotification("$/plugin/full", pluginData);

    CHECK(handled);
    REQUIRE(platform->rootSourceNode);
    CHECK_EQ(platform->rootSourceNode->className, "DataModel");

    auto testServiceNode = platform->rootSourceNode->findChild("TestService");
    REQUIRE(testServiceNode);
    CHECK((*testServiceNode)->pluginManaged);
}

TEST_CASE_FIXTURE(Fixture, "handle_notification_routes_plugin_clear_notification")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // First set up a sourcemap with a plugin-managed child
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "filePaths": ["src/shared.luau"]
                }
            ]
        }
    )");

    // Add a plugin-managed child
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ServerStorage",
                    "ClassName": "ServerStorage"
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    REQUIRE(platform->rootSourceNode->findChild("ServerStorage"));

    // Call handleNotification with $/plugin/clear method
    bool handled = platform->handleNotification("$/plugin/clear", std::nullopt);

    CHECK(handled);
    // Plugin-managed child should be removed
    CHECK_FALSE(platform->rootSourceNode->findChild("ServerStorage"));
    // Filesystem-sourced child should remain
    REQUIRE(platform->rootSourceNode->findChild("ReplicatedStorage"));
}


TEST_CASE_FIXTURE(Fixture, "plugin_prunes_children_removed_from_plugin_info")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // First plugin update adds two children
    auto pluginData1 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildA", "ClassName": "Folder" },
                { "Name": "ChildB", "ClassName": "Folder" }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData1);

    REQUIRE(platform->rootSourceNode);
    REQUIRE(platform->rootSourceNode->findChild("ChildA"));
    REQUIRE(platform->rootSourceNode->findChild("ChildB"));

    // Second plugin update removes ChildB
    auto pluginData2 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildA", "ClassName": "Folder" }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData2);

    // ChildA should still exist
    REQUIRE(platform->rootSourceNode->findChild("ChildA"));
    // ChildB should be pruned
    CHECK_FALSE(platform->rootSourceNode->findChild("ChildB"));
}

TEST_CASE_FIXTURE(Fixture, "plugin_nodes_do_not_accumulate_in_the_sourcemap_allocator")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    json tree = {{"Name", "game"}, {"ClassName", "DataModel"}, {"Children", json::array()}};

    for (int i = 0; i < 8; ++i)
    {
        tree["Children"] = json::array({{{"Name", "Child" + std::to_string(i)}, {"ClassName", "Folder"}}});
        platform->onStudioPluginFullChange(tree, true);
    }

    REQUIRE(platform->rootSourceNode);
    CHECK(platform->sourceNodeAllocator.size() == 1);
    CHECK(platform->pluginSourceNodeAllocator.size() <= 2);
    platform->onStudioPluginClear();
    CHECK(platform->pluginSourceNodeAllocator.size() == 0);
}

TEST_CASE_FIXTURE(Fixture, "external_reader_replaces_transient_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    for (int i = 0; i < 8; ++i)
    {
        json tree = {{"Name", "game"}, {"ClassName", "DataModel"},
            {"Children", json::array({{{"Name", "Child" + std::to_string(i)}, {"ClassName", "Folder"}}})}};
        Luau::TypedAllocator<PluginNode> allocator;
        auto* root = PluginNode::fromJson(tree, allocator);
        platform->onDmReaderFullChange(root, std::move(allocator));
        CHECK(platform->sourceNodeAllocator.size() == 1);
        CHECK(platform->pluginSourceNodeAllocator.size() == 1);
    }
    platform->onStudioPluginClear();
    CHECK(platform->pluginSourceNodeAllocator.size() == 0);
}

TEST_CASE_FIXTURE(Fixture, "executor_node_churn_reuses_removed_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"({
        "Name": "game", "ClassName": "DataModel", "DebugId": "game",
        "Children": [{"Name": "Workspace", "ClassName": "Workspace", "DebugId": "workspace"}]
    })"), true);
    auto workspaceNode = platform->rootSourceNode->findChild("Workspace");
    REQUIRE(workspaceNode);

    for (int i = 0; i < 8; ++i)
    {
        const std::string id = "child" + std::to_string(i);
        json add = {{"diffs", json::array({{{"type", "add"}, {"parentDebugId", "workspace"},
                                     {"info", {{"name", id}, {"className", "Folder"}, {"debugId", id}}}}})}};
        CHECK(platform->handleNotification("$/executor/update", add));
        auto child = (*workspaceNode)->findChild(id);
        REQUIRE(child);
        const std::string uri = "luau-internal-source://bytecode/executor/" + id + "/Module.luau";
        (*child)->filePaths = {uri};
        platform->generatedModuleSources[uri] = "stub";
        platform->generatedModuleBytecodes[uri] = "bytecode";
        platform->decompiledModuleSources[uri] = {"bytecode", "source"};
        platform->requestedModuleSources[uri] = {1, "bytecode"};
        CHECK(platform->handleNotification("$/executor/update", json{{"diffs", json::array({{{"type", "remove"}, {"debugId", id}}})}}));
        CHECK(platform->generatedModuleSources.empty());
        CHECK(platform->generatedModuleBytecodes.empty());
        CHECK(platform->decompiledModuleSources.empty());
        CHECK(platform->requestedModuleSources.empty());
    }

    CHECK(platform->pluginSourceNodeAllocator.size() <= 2);
    platform->onStudioPluginClear();
    CHECK(platform->pluginSourceNodeAllocator.size() == 0);
}

TEST_CASE_FIXTURE(Fixture, "plugin_update_removes_stale_path_map_entries_for_pruned_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData1 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildA", "ClassName": "Folder" },
                { "Name": "ChildB", "ClassName": "ModuleScript", "FilePaths": ["ChildB.luau"] }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData1);

    auto childBUri = workspace.rootUri.resolvePath("ChildB.luau");
    REQUIRE(platform->virtualPathsToSourceNodes.count("game/ChildB") == 1);
    REQUIRE(platform->resolveToVirtualPath(childBUri) == "game/ChildB");

    // Second plugin update prunes ChildB
    auto pluginData2 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildA", "ClassName": "Folder" }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData2);

    // The path maps must not retain entries pointing at the pruned node, otherwise later
    // type checks can resolve the node and resurrect its freed cached types
    CHECK(platform->virtualPathsToSourceNodes.count("game/ChildB") == 0);
    CHECK_FALSE(platform->resolveToVirtualPath(childBUri));
}

TEST_CASE_FIXTURE(Fixture, "executor_overlay_preserves_lazy_stub_paths_across_hierarchy_updates")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    auto withStub = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "Module", "ClassName": "ModuleScript", "FilePaths": ["lazy-stub.luau"] }
            ]
        }
    )");
    auto hierarchyOnly = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "Module", "ClassName": "ModuleScript" }
            ]
        }
    )");

    platform->onStudioPluginFullChange(withStub, true);
    auto module = platform->rootSourceNode->findChild("Module");
    REQUIRE(module);
    REQUIRE((*module)->filePaths.size() == 1);
    const auto stubPath = (*module)->filePaths.front();

    platform->onStudioPluginFullChange(hierarchyOnly, true);
    module = platform->rootSourceNode->findChild("Module");
    REQUIRE(module);
    CHECK((*module)->filePaths == std::vector<std::string>{stubPath});

    platform->onStudioPluginFullChange(hierarchyOnly, false);
    module = platform->rootSourceNode->findChild("Module");
    REQUIRE(module);
    CHECK((*module)->filePaths.empty());
}

TEST_CASE_FIXTURE(Fixture, "executor_overlay_hydrates_globals_with_non_datamodel_project_root")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    loadSourcemap(R"(
        {
            "name": "mspaint",
            "className": "Folder",
            "children": [
                { "name": "ProjectModule", "className": "ModuleScript", "filePaths": ["ProjectModule.luau"] }
            ]
        }
    )");

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Workspace",
                    "ClassName": "Workspace",
                    "Children": [
                        { "Name": "asdklfjklasdfasdflk", "ClassName": "Model" }
                    ]
                }
            ]
        }
    )"), true);

    auto result = check(R"(
        --!strict
        local liveModel = game.Workspace.asdklfjklasdfasdflk
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("liveModel")) == "Instance");

    auto [source, marker] = sourceWithMarker("local liveModel = game.Workspace.|");
    auto uri = newDocument("relay-completion.luau", source);
    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{uri};
    params.position = marker;
    auto completions = workspace.completion(params, nullptr);
    CHECK(std::any_of(completions.begin(), completions.end(), [](const lsp::CompletionItem& item) {
        return item.label == "asdklfjklasdfasdflk";
    }));

    REQUIRE(platform->rootSourceNode);
    CHECK(platform->rootSourceNode->className == "Folder");
    CHECK(platform->resolveToVirtualPath(workspace.rootUri.resolvePath("ProjectModule.luau")) == "ProjectRoot/ProjectModule");
    CHECK(platform->virtualPathsToSourceNodes.count("game/Workspace/asdklfjklasdfasdflk") == 1);
}

TEST_CASE_FIXTURE(Fixture, "live modules without bytecode remain requireable through cloneref")
{
    loadDefinition("executor", "declare function cloneref<T>(value: T): T");
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"({
        "Name": "game", "ClassName": "DataModel", "Children": [{
            "Name": "ReplicatedStorage", "ClassName": "ReplicatedStorage", "Children": [
                { "Name": "TestModule", "ClassName": "ModuleScript", "FilePaths": ["internal://test/game.ReplicatedStorage.TestModule"] },
                { "Name": "MissingFile", "ClassName": "ModuleScript", "FilePaths": ["missing.luau"] }
            ]
        }]
    })"));
    const std::string source = "local ReplicatedStorage = cloneref(game:GetService('ReplicatedStorage'))\n"
                               "local TestModule = require(ReplicatedStorage.TestModule)";
    LUAU_LSP_REQUIRE_NO_ERRORS(check(source));
    CHECK(Luau::is<Luau::AnyType>(Luau::follow(requireType("TestModule"))));
    for (const auto* missing : {"DoesNotExist", "MissingFile"})
    {
        auto invalid = newDocument(std::string(missing) + ".luau", "local M = require(game.ReplicatedStorage." + std::string(missing) + ")");
        CHECK_FALSE(workspace.checkStrict(workspace.fileResolver.getModuleName(invalid), nullptr, true).errors.empty());
    }

    auto doc = newDocument("live-module.luau", source);
    const auto name = workspace.fileResolver.getModuleName(doc);
    LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(name, nullptr, true));
    const std::string uri = "luau-internal-source://bytecode/test/TestModule.luau";
    json tree = {{"Name", "game"}, {"ClassName", "DataModel"},
        {"Children", json::array({{{"Name", "ReplicatedStorage"}, {"ClassName", "ReplicatedStorage"},
            {"Children", json::array({{{"Name", "TestModule"}, {"ClassName", "ModuleScript"}, {"FilePaths", {uri}}}})}}})},
        {"ModuleSources", {{uri, "return { Answer = 42 }"}}}};
    CHECK(platform->handleNotification("$/executor/full", json{{"tree", tree}}));
    LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(name, nullptr, true));
    auto module = workspace.getModule(name, true);
    REQUIRE(module);
    auto ty = getType(module, "TestModule");
    REQUIRE(ty);
    CHECK(Luau::is<Luau::TableType>(Luau::follow(*ty)));
    platform->onStudioPluginClear();
    CHECK_FALSE(check(source).errors.empty());
}

TEST_CASE_FIXTURE(Fixture, "generated module sources stay internal across relay sync and clear")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    const std::string internal = "luau-internal-source://bytecode/test/Module.luau";
    json tree = {
        {"Name", "game"}, {"ClassName", "DataModel"},
        {"Children", json::array({{
            {"Name", "Module"}, {"ClassName", "ModuleScript"}, {"FilePaths", {internal}}
        }})},
        {"ModuleSources", {{internal, "return { GetControls = function(self: any) end }"}}}
    };
    CHECK(platform->handleNotification("$/executor/full", json{{"tree", tree}}));
    CHECK(platform->resolveToRealPath("game/Module") == Uri::parse(internal));
    auto source = workspace.fileResolver.readSource("game/Module");
    REQUIRE(source);
    CHECK(source->source == tree["ModuleSources"][internal]);
    auto viewSource = workspace.fileResolver.readSource(workspace.fileResolver.getModuleName(Uri::parse(internal)));
    REQUIRE(viewSource);
    CHECK(viewSource->source == source->source);
    auto relay = platform->getDataModelTree();
    REQUIRE(relay);
    CHECK((*relay)["ModuleSources"] == tree["ModuleSources"]);

    auto uri = newDocument("internal-require.luau", "local M = require(game.Module)\nM:");
    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{uri};
    params.position = {1, 2};
    for (const auto* method : {"GetControls", "GetCameras"})
    {
        tree["ModuleSources"][internal] = std::string("return { ") + method + " = function(self: any) end }";
        CHECK(platform->handleNotification("$/executor/full", json{{"tree", tree}}));
        auto results = workspace.completion(params, nullptr);
        CHECK(std::any_of(results.begin(), results.end(), [&](const auto& item) { return item.label == method; }));
    }
    platform->generatedModuleBytecodes[internal] = "ZHVtbXk=";
    CHECK(platform->handleNotification("$/roblox/moduleSourceProvider", json{{"enabled", true}}));
    client->notificationQueue.clear();
    REQUIRE(workspace.fileResolver.readSource("game/Module"));
    uint64_t requestId = 0;
    for (const auto& [method, params] : client->notificationQueue)
        if (method == "$/roblox/decompileModule")
        {
            REQUIRE(params);
            requestId = params->at("id").get<uint64_t>();
            CHECK(params->at("bytecode") == "ZHVtbXk=");
        }
    REQUIRE(requestId != 0);
    auto notifications = client->notificationQueue.size();
    REQUIRE(workspace.fileResolver.readSource("game/Module"));
    CHECK(client->notificationQueue.size() == notifications);
    json response = {{"id", requestId}, {"uri", internal}, {"source", "return { DecompilerExport = function(self: any) end }"}};
    CHECK(platform->handleNotification("$/roblox/moduleSource", response));
    CHECK(workspace.fileResolver.readSource("game/Module")->source == response["source"]);
    auto decompiled = workspace.completion(params, nullptr);
    CHECK(std::any_of(decompiled.begin(), decompiled.end(), [](const auto& item) { return item.label == "DecompilerExport"; }));
    CHECK(std::none_of(decompiled.begin(), decompiled.end(), [](const auto& item) { return item.label == "GetCameras"; }));
    CHECK(platform->handleNotification("$/roblox/moduleSourceProvider", json{{"enabled", false}}));
    CHECK(platform->handleNotification("$/roblox/moduleSource", response));
    CHECK(workspace.fileResolver.readSource("game/Module")->source != response["source"]);
    CHECK(platform->decompiledModuleSources.empty());
    auto fallback = workspace.completion(params, nullptr);
    CHECK(std::any_of(fallback.begin(), fallback.end(), [](const auto& item) { return item.label == "GetCameras"; }));
    CHECK(std::none_of(fallback.begin(), fallback.end(), [](const auto& item) { return item.label == "DecompilerExport"; }));
    platform->onStudioPluginClear();
    CHECK(platform->generatedModuleSources.empty());
    CHECK_FALSE(workspace.fileResolver.readSource(internal));
}

TEST_CASE_FIXTURE(Fixture, "dm_reader_relay_serializes_the_current_plugin_tree_on_demand")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"(
        {
            "Name": "game", "ClassName": "DataModel", "ChildrenComplete": true,
            "Children": [
                {
                    "Name": "Workspace", "ClassName": "Workspace", "ChildrenComplete": true,
                    "Children": [
                        { "Name": "PlayerStats", "ClassName": "Folder", "ChildrenComplete": false }
                    ]
                }
            ]
        }
    )"), true);

    auto tree = platform->getDataModelTree();
    REQUIRE(tree);
    CHECK_EQ((*tree)["Name"], "game");
    CHECK_EQ((*tree)["Children"][0]["Name"], "Workspace");
    CHECK_EQ((*tree)["Children"][0]["Children"][0]["Name"], "PlayerStats");
    CHECK_FALSE((*tree)["Children"][0]["Children"][0]["ChildrenComplete"].get<bool>());
}

TEST_CASE_FIXTURE(Fixture, "executor_incrementally_syncs_unbounded_hierarchy")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"(
        {
            "Name": "game", "ClassName": "DataModel", "DebugId": "game",
            "Children": [
                { "Name": "Workspace", "ClassName": "Workspace", "DebugId": "workspace" }
            ]
        }
    )"), true);

    CHECK(platform->handleNotification("$/executor/update", json::parse(R"(
        {
            "complete": false,
            "diffs": [
                {
                    "type": "add", "parentDebugId": "workspace",
                    "info": { "name": "PlayerStats", "className": "Folder", "debugId": "stats", "children": [] }
                },
                {
                    "type": "add", "parentDebugId": "stats",
                    "info": { "name": "AnyDepth", "className": "Folder", "debugId": "deep", "children": [] }
                }
            ]
        }
    )")));
    CHECK(platform->handleNotification("$/executor/update", json::parse(R"({ "complete": true, "diffs": [] })")));

    auto workspaceNode = platform->rootSourceNode->findChild("Workspace");
    REQUIRE(workspaceNode);
    auto statsNode = (*workspaceNode)->findChild("PlayerStats");
    REQUIRE(statsNode);
    REQUIRE((*statsNode)->findChild("AnyDepth"));
    CHECK(platform->virtualPathsToSourceNodes.count("game/Workspace/PlayerStats/AnyDepth") == 1);

    CHECK(platform->handleNotification("$/executor/update", json::parse(R"(
        { "diffs": [{ "type": "remove", "debugId": "stats" }] }
    )")));
    CHECK_FALSE((*workspaceNode)->findChild("PlayerStats"));
    CHECK(platform->virtualPathsToSourceNodes.count("game/Workspace/PlayerStats/AnyDepth") == 0);
}

TEST_CASE_FIXTURE(Fixture, "executor_lazily_expands_the_completed_instance_type")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onStudioPluginFullChange(json::parse(R"(
        {
            "Name": "game", "ClassName": "DataModel", "DebugId": "game", "ChildrenComplete": true,
            "Children": [
                {
                    "Name": "Workspace", "ClassName": "Workspace", "DebugId": "workspace", "ChildrenComplete": true,
                    "Children": [
                        { "Name": "PlayerStats", "ClassName": "Folder", "DebugId": "stats", "ChildrenComplete": false }
                    ]
                }
            ]
        }
    )"), true);

    auto workspaceNode = platform->rootSourceNode->findChild("Workspace");
    REQUIRE(workspaceNode);
    auto statsNode = (*workspaceNode)->findChild("PlayerStats");
    REQUIRE(statsNode);
    CHECK_FALSE((*statsNode)->childrenComplete);

    auto checkResult = check("local value = game.Workspace.PlayerStats");
    LUAU_LSP_REQUIRE_NO_ERRORS(checkResult);
    CHECK_EQ(Luau::toString(requireType("value")), "Instance");

    auto [source, marker] = sourceWithMarker("local value = game.Workspace.PlayerStats.|");
    auto uri = newDocument("lazy.luau", source);
    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{uri};
    params.position = marker;

    client->notificationQueue.clear();
    workspace.completion(params, nullptr);
    bool requestedExpansion = false;
    for (const auto& notification : client->notificationQueue)
    {
        const auto& method = notification.first;
        const auto& notificationParams = notification.second;
        if (method == "$/executor/expand" && notificationParams && notificationParams->value("debugId", "") == "stats")
            requestedExpansion = true;
    }
    CHECK(requestedExpansion);

    CHECK(platform->handleNotification("$/executor/update", json::parse(R"(
        {
            "diffs": [
                {
                    "type": "add", "parentDebugId": "stats",
                    "info": {
                        "name": "notpoiu_1", "className": "Folder", "debugId": "child",
                        "childrenComplete": false, "children": []
                    }
                }
            ],
            "expanded": ["stats"]
        }
    )")));
    CHECK((*statsNode)->childrenComplete);

    auto results = workspace.completion(params, nullptr);
    CHECK(std::any_of(results.begin(), results.end(), [](const lsp::CompletionItem& item) { return item.label == "notpoiu_1"; }));
}

TEST_CASE_FIXTURE(Fixture, "plugin_update_clears_cached_types_on_pruned_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData1 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildB", "ClassName": "Folder" }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData1);

    auto childB = platform->rootSourceNode->findChild("ChildB");
    REQUIRE(childB);
    const SourceNode* childBNode = *childB;

    // Simulate a type having been generated and cached for this node during a previous check
    childBNode->tys.insert_or_assign(&workspace.frontend.globals, workspace.frontend.builtinTypes->anyType);

    // Second plugin update prunes ChildB. The node stays allocated but is detached from the
    // tree, so clearSourcemapTypes can no longer reach it - the cache must be cleared on prune
    auto pluginData2 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": []
        }
    )");
    platform->onStudioPluginFullChange(pluginData2);

    CHECK_FALSE(platform->rootSourceNode->findChild("ChildB"));
    CHECK(childBNode->tys.empty());
}

TEST_CASE_FIXTURE(Fixture, "plugin_clear_clears_cached_types_on_pruned_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                { "Name": "ChildB", "ClassName": "ModuleScript", "FilePaths": ["ChildB.luau"] }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    auto childB = platform->rootSourceNode->findChild("ChildB");
    REQUIRE(childB);
    (*childB)->tys.insert_or_assign(&workspace.frontend.globals, workspace.frontend.builtinTypes->anyType);

    auto childBUri = workspace.rootUri.resolvePath("ChildB.luau");
    REQUIRE(platform->resolveToVirtualPath(childBUri) == "game/ChildB");

    platform->onStudioPluginClear();

    CHECK_FALSE(platform->rootSourceNode->findChild("ChildB"));
    CHECK(platform->pluginSourceNodeAllocator.size() == 0);
    CHECK(platform->virtualPathsToSourceNodes.count("game/ChildB") == 0);
    CHECK_FALSE(platform->resolveToVirtualPath(childBUri));
}

// Use-after-free regression test: without proper cleanup on prune, the pruned node remains
// reachable through stale path map entries and its cached types point into the destroyed
// instanceTypes arena, so a later check binds `script` to a freed type (crashes under ASAN)
TEST_CASE_FIXTURE(Fixture, "plugin_prune_does_not_leave_dangling_types_reachable_by_later_checks")
{
    client->globalConfig.diagnostics.strictDatamodelTypes = true;

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData1 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Folder",
                    "ClassName": "Folder",
                    "Children": [
                        { "Name": "Script", "ClassName": "ModuleScript", "FilePaths": ["script.luau"] }
                    ]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData1);

    // Check a document backed by the plugin-provided node: `script` is bound to a
    // sourcemap-generated type, which gets cached on the source node
    auto uri = newDocument("script.luau", R"(
        local p = script.Parent
        return {}
    )");
    workspace.frontend.check(workspace.fileResolver.getModuleName(uri));

    // Prune the subtree. This destroys and rebuilds the instanceTypes arena, and internally
    // triggers a recheck of the (dirty) managed document via recomputeDiagnostics
    auto pluginData2 = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": []
        }
    )");
    platform->onStudioPluginFullChange(pluginData2);

    // A later fresh check must also not be able to reach the pruned node
    auto moduleName = workspace.fileResolver.getModuleName(uri);
    workspace.frontend.markDirty(moduleName);
    workspace.frontend.check(moduleName);
    CHECK(workspace.frontend.getSourceModule(moduleName));
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_update_invalidates_stale_module_type_graphs")
{
    // Use an unmanaged on-disk file: recomputeDiagnostics (triggered by the sourcemap update
    // when expressive DataModel types are enabled) would immediately recheck a managed file,
    // which prevents observing the invalidation
    auto uri = Uri::file(tempDir.write_child("foo.luau", "local x = 1"));
    auto moduleName = workspace.fileResolver.getModuleName(uri);

    workspace.frontend.check(moduleName);
    REQUIRE(workspace.frontend.allModuleDependenciesValid(moduleName, /* forAutocomplete= */ false));

    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": []
        }
    )");

    // The retained type graph of an already-checked module may reference the sourcemap types
    // that were just destroyed. It must not be considered valid for incremental (fragment)
    // autocomplete until the module has been rechecked
    CHECK_FALSE(workspace.frontend.allModuleDependenciesValid(moduleName, /* forAutocomplete= */ false));
    CHECK_FALSE(workspace.frontend.allModuleDependenciesValid(moduleName, /* forAutocomplete= */ true));

    // A recheck makes the module valid again
    workspace.frontend.check(moduleName);
    CHECK(workspace.frontend.allModuleDependenciesValid(moduleName, /* forAutocomplete= */ false));
}

TEST_CASE_FIXTURE(Fixture, "nested_plugin_children_are_all_marked_plugin_managed")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Level1",
                    "ClassName": "Folder",
                    "Children": [
                        {
                            "Name": "Level2",
                            "ClassName": "Folder",
                            "Children": [
                                {
                                    "Name": "Level3",
                                    "ClassName": "Part"
                                }
                            ]
                        }
                    ]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    REQUIRE(platform->rootSourceNode);

    auto level1 = platform->rootSourceNode->findChild("Level1");
    REQUIRE(level1);
    CHECK((*level1)->pluginManaged);

    auto level2 = (*level1)->findChild("Level2");
    REQUIRE(level2);
    CHECK((*level2)->pluginManaged);

    auto level3 = (*level2)->findChild("Level3");
    REQUIRE(level3);
    CHECK((*level3)->pluginManaged);
}

TEST_CASE("source_node_contains_file_paths_returns_true_when_node_has_file_paths")
{
    Luau::TypedAllocator<SourceNode> allocator;

    auto node = allocator.allocate(SourceNode("Module", "ModuleScript", {"src/module.luau"}, {}));

    CHECK(node->containsFilePaths());
}

TEST_CASE("source_node_contains_file_paths_returns_true_when_descendant_has_file_paths")
{
    Luau::TypedAllocator<SourceNode> allocator;

    auto child = allocator.allocate(SourceNode("Module", "ModuleScript", {"src/module.luau"}, {}));
    auto parent = allocator.allocate(SourceNode("Folder", "Folder", {}, {child}));
    auto root = allocator.allocate(SourceNode("game", "DataModel", {}, {parent}));

    CHECK(root->containsFilePaths());
    CHECK(parent->containsFilePaths());
    CHECK(child->containsFilePaths());
}

TEST_CASE("source_node_contains_file_paths_returns_false_when_no_file_paths_in_tree")
{
    Luau::TypedAllocator<SourceNode> allocator;

    auto child = allocator.allocate(SourceNode("Part", "Part", {}, {}));
    auto parent = allocator.allocate(SourceNode("Folder", "Folder", {}, {child}));
    auto root = allocator.allocate(SourceNode("game", "DataModel", {}, {parent}));

    CHECK_FALSE(root->containsFilePaths());
    CHECK_FALSE(parent->containsFilePaths());
    CHECK_FALSE(child->containsFilePaths());
}

TEST_CASE_FIXTURE(Fixture, "plugin_node_from_json_parses_file_paths")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "Module",
            "ClassName": "ModuleScript",
            "FilePaths": ["src/module.luau", "src/module.meta.json"]
        }
    )");

    platform->pluginNodeAllocator.clear();
    auto pluginNode = PluginNode::fromJson(pluginData, platform->pluginNodeAllocator);

    CHECK_EQ(pluginNode->name, "Module");
    CHECK_EQ(pluginNode->className, "ModuleScript");
    CHECK_EQ(pluginNode->filePaths.size(), 2);
}

TEST_CASE_FIXTURE(Fixture, "plugin_node_from_json_handles_empty_file_paths")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "Folder",
            "ClassName": "Folder",
            "FilePaths": []
        }
    )");

    platform->pluginNodeAllocator.clear();
    auto pluginNode = PluginNode::fromJson(pluginData, platform->pluginNodeAllocator);

    CHECK_EQ(pluginNode->filePaths.size(), 0);
}

TEST_CASE_FIXTURE(Fixture, "plugin_node_from_json_handles_missing_file_paths")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    auto pluginData = json::parse(R"(
        {
            "Name": "Part",
            "ClassName": "Part"
        }
    )");

    platform->pluginNodeAllocator.clear();
    auto pluginNode = PluginNode::fromJson(pluginData, platform->pluginNodeAllocator);

    CHECK_EQ(pluginNode->filePaths.size(), 0);
}

TEST_CASE_FIXTURE(Fixture, "plugin_file_paths_propagate_to_source_node_during_hydration")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());

    // Create a sourcemap with an empty filePaths node
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": []
        }
    )");

    // Apply plugin info with filePaths
    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Module",
                    "ClassName": "ModuleScript",
                    "FilePaths": ["src/module.luau"]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    auto moduleNode = platform->rootSourceNode->findChild("Module");
    REQUIRE(moduleNode);
    CHECK_EQ((*moduleNode)->filePaths.size(), 1);
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_file_change_detection_works_with_simple_filename")
{
    client->globalConfig.sourcemap.sourcemapFile = "sourcemap.json";
    client->notificationQueue.clear();

    lsp::FileEvent event;
    event.uri = workspace.rootUri.resolvePath("sourcemap.json");
    event.type = lsp::FileChangeType::Changed;

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onDidChangeWatchedFiles(event);

    bool foundLogMessage = false;
    for (const auto& [method, params] : client->notificationQueue)
    {
        if (method == "window/logMessage" && params)
        {
            auto message = params->value("message", "");
            if (message.find("Registering sourcemap changed") != std::string::npos)
            {
                foundLogMessage = true;
                break;
            }
        }
    }
    CHECK(foundLogMessage);
}

TEST_CASE_FIXTURE(Fixture, "sourcemap_file_change_detection_works_with_relative_paths")
{
    client->globalConfig.sourcemap.sourcemapFile = "subdir/sourcemap.json";
    client->notificationQueue.clear();

    lsp::FileEvent event;
    event.uri = workspace.rootUri.resolvePath("subdir/sourcemap.json");
    event.type = lsp::FileChangeType::Changed;

    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    platform->onDidChangeWatchedFiles(event);

    bool foundLogMessage = false;
    for (const auto& [method, params] : client->notificationQueue)
    {
        if (method == "window/logMessage" && params)
        {
            auto message = params->value("message", "");
            if (message.find("Registering sourcemap changed") != std::string::npos)
            {
                foundLogMessage = true;
                break;
            }
        }
    }
    CHECK(foundLogMessage);
}

TEST_CASE_FIXTURE(Fixture, "plugin_update_clears_cached_sourcemap_types_on_nodes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    loadSourcemap(R"(
        {
            "name": "game",
            "className": "DataModel",
            "children": [
                {
                    "name": "ReplicatedStorage",
                    "className": "ReplicatedStorage",
                    "children": [
                        {
                            "name": "Shared",
                            "className": "Folder",
                            "children": [{ "name": "Remotes", "className": "Part" }]
                        }
                    ]
                }
            ]
        }
    )");
    auto originalRootNode = platform->rootSourceNode;

    auto document = newDocument("foo.luau", R"(
        local ReplicatedStorage = game:GetService("ReplicatedStorage")
        local Remotes = require(ReplicatedStorage.Shared.Remotes)
    )");

    lsp::HoverParams params;
    params.textDocument = {document};
    params.position = lsp::Position{2, 59};
    auto hover = workspace.hover(params, nullptr);

    REQUIRE(hover);
    CHECK_EQ(hover->contents.value, codeBlock("luau", "Part"));

    auto pluginData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "ReplicatedStorage",
                    "ClassName": "ReplicatedStorage",
                    "FilePaths": [],
                    "Children": [
                        {
                            "Name": "SharedModule",
                            "ClassName": "Part",
                            "FilePaths": ["src/ReplicatedStorage/SharedModule.luau"],
                            "Children": []
                        }
                    ]
                }
            ]
        }
    )");
    platform->onStudioPluginFullChange(pluginData);

    // After a plugin update, we still re-use the old root source node
    CHECK_EQ(originalRootNode, platform->rootSourceNode);

    auto hover2 = workspace.hover(params, nullptr);
    REQUIRE(hover2);
    CHECK_EQ(hover2->contents.value, codeBlock("luau", "Part"));
}

TEST_CASE_FIXTURE(Fixture, "source_node_get_script_context_resolution")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform);

    auto instanceData = json::parse(R"(
        {
            "Name": "game",
            "ClassName": "DataModel",
            "Children": [
                {
                    "Name": "Workspace",
                    "ClassName": "Workspace",
                    "Children": [
                        { "Name": "SharedModule", "ClassName": "ModuleScript" },
                        { "Name": "LocalScriptInWorkspace", "ClassName": "LocalScript" },
                        { "Name": "ScriptInWorkspace", "ClassName": "Script" }
                    ]
                },
                {
                    "Name": "ServerScriptService",
                    "ClassName": "ServerScriptService",
                    "Children": [
                        {
                            "Name": "Folder",
                            "ClassName": "Folder",
                            "Children": [
                                { "Name": "NestedServerModule", "ClassName": "ModuleScript" }
                            ]
                        }
                    ]
                },
                {
                    "Name": "StarterPlayer",
                    "ClassName": "StarterPlayer",
                    "Children": [
                        { "Name": "ClientModule", "ClassName": "ModuleScript" }
                    ]
                }
            ]
        }
    )");

    platform->onStudioPluginFullChange(instanceData);
    REQUIRE(platform->rootSourceNode);
    auto root = platform->rootSourceNode;

    auto workspaceNode = root->findChild("Workspace");
    REQUIRE(workspaceNode);
    auto sharedModule = (*workspaceNode)->findChild("SharedModule");
    REQUIRE(sharedModule);
    CHECK_EQ((*sharedModule)->scriptContext, ScriptContext::Shared);

    auto localInWorkspace = (*workspaceNode)->findChild("LocalScriptInWorkspace");
    REQUIRE(localInWorkspace);
    CHECK_EQ((*localInWorkspace)->scriptContext, ScriptContext::Client);

    auto scriptInWorkspace = (*workspaceNode)->findChild("ScriptInWorkspace");
    REQUIRE(scriptInWorkspace);
    CHECK_EQ((*scriptInWorkspace)->scriptContext, ScriptContext::Server);

    auto sss = root->findChild("ServerScriptService");
    REQUIRE(sss);
    auto folder = (*sss)->findChild("Folder");
    REQUIRE(folder);
    auto nestedServerModule = (*folder)->findChild("NestedServerModule");
    REQUIRE(nestedServerModule);
    CHECK_EQ((*nestedServerModule)->scriptContext, ScriptContext::Server);

    auto starterPlayer = root->findChild("StarterPlayer");
    REQUIRE(starterPlayer);
    auto clientModule = (*starterPlayer)->findChild("ClientModule");
    REQUIRE(clientModule);
    CHECK_EQ((*clientModule)->scriptContext, ScriptContext::Client);
}


struct InstanceCollectionFixture : Fixture
{
    InstanceCollectionFixture()
    {
        client->globalConfig.diagnostics.strictDatamodelTypes = true;
        client->globalConfig.completion.inferInstanceCollections = true;
        loadDefinition("@collections", R"(--#METADATA#{"SERVICES": ["Players"]}
            declare extern type Folder extends Instance with end
            declare extern type Model extends Instance with end
            declare extern type Accessory extends Instance with end
            declare extern type Player extends Instance with Character: Model? end
            declare extern type Players extends Instance with function GetPlayers(self): {Player} end
            declare workspace: Workspace
        )");
        json first = {{"name", "Character"}, {"className", "Model"}, {"children", json::array({
            {{"name", "HumanoidRootPart"}, {"className", "Part"}},
            {{"name", "Pal Hair"}, {"className", "Accessory"}, {"children", json::array({
                {{"name", "Handle"}, {"className", "Part"}}
            })}}
        })}};
        json second = {{"name", "Character"}, {"className", "Model"}, {"children", json::array({
            {{"name", "HumanoidRootPart"}, {"className", "Part"}},
            {{"name", "Cap"}, {"className", "Accessory"}, {"children", json::array({
                {{"name", "Grip"}, {"className", "Part"}}
            })}}
        })}};
        json players = {{"name", "Players"}, {"className", "Players"}, {"children", json::array({
            {{"name", "DummyOne"}, {"className", "Player"}, {"children", json::array({first})}},
            {{"name", "DummyTwo"}, {"className", "Player"}, {"children", json::array({second})}}
        })}};
        first["name"] = "DummyOne";
        first["debugId"] = "character-one";
        second["name"] = "DummyTwo";
        second["debugId"] = "character-two";
        players["children"][0]["debugId"] = "player-one";
        players["children"][0]["characterDebugId"] = "character-one";
        players["children"][0]["children"] = json::array();
        players["children"][1]["debugId"] = "player-two";
        players["children"][1]["characterDebugId"] = "character-two";
        players["children"][1]["children"] = json::array();
        json models = {{"name", "Models"}, {"className", "Folder"}, {"children", json::array({first, second})}};
        loadSourcemap(json{{"name", "Game"}, {"className", "DataModel"}, {"children", json::array({players, models})}}.dump());
    }

    std::vector<lsp::CompletionItem> complete(const std::string& source)
    {
        auto [text, position] = sourceWithMarker(source);
        auto uri = newDocument("collections.luau", text);
        lsp::CompletionParams params;
        params.textDocument = lsp::TextDocumentIdentifier{uri};
        params.position = position;
        return workspace.completion(params, nullptr);
    }

    static bool has(const std::vector<lsp::CompletionItem>& items, const std::string& name)
    {
        return std::any_of(items.begin(), items.end(), [&](const auto& item) { return item.label == name; });
    }
};

TEST_CASE_FIXTURE(InstanceCollectionFixture, "player_collection_suggests_only_shared_character_children")
{
    auto items = complete(R"(
        for _, player in game:GetService("Players"):GetPlayers() do
            player.Character.|
        end
    )");
    CHECK(has(items, "HumanoidRootPart"));
    CHECK_FALSE(has(items, "Pal Hair"));
    CHECK_FALSE(has(items, "Cap"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "instance_collection_completion_does_not_repeat_class_names")
{
    std::string source = "for _, player in game.Players:GetPlayers() do\npla|\nend";
    std::string name = "player";
    std::string detail = "Player";
    SUBCASE("player") {}
    SUBCASE("character")
    {
        source = "for _, player in game.Players:GetPlayers() do\nlocal character = player.Character\nchar|\nend";
        name = "character";
        detail = "Model";
    }
    auto items = complete(source);
    auto item = std::find_if(items.begin(), items.end(), [&](const auto& entry) { return entry.label == name; });
    REQUIRE(item != items.end());
    CHECK_EQ(item->detail, detail);
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "collection_child_lookup_suggests_all_possible_children")
{
    std::string method = "FindFirstChild";
    SUBCASE("FindFirstChild") {}
    SUBCASE("WaitForChild") { method = "WaitForChild"; }
    auto items = complete("for _, player in game.Players:GetPlayers() do\nplayer.Character:" + method + "(\"|\")\nend");
    CHECK(has(items, "Pal Hair"));
    CHECK(has(items, "Cap"));
    CHECK(has(items, "HumanoidRootPart"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "collection_name_comparison_filters_instances")
{
    ScopedFastFlag readTypeCheck{FFlag::LuauCheckReadTyWhenRelatingExtern, true};
    loadSourcemap(R"({"name":"Game","className":"DataModel","children":[
        {"name":"Workspace","className":"Workspace","children":[
            {"name":"DummyCharacter","className":"Model","debugId":"dummy-character","childrenComplete":false,
                "children":[{"name":"HumanoidRootPart","className":"Part"}]},
            {"name":"Other","className":"Folder"}
        ]}
    ]})");
    std::string source = "for _, inst in workspace:GetChildren() do\nif inst.Name == \"DummyCharacter\" then\ninst.Hu|\nend\nend";
    bool expected = true;
    SUBCASE("matching name") {}
    SUBCASE("other names")
    {
        source = "for _, inst in workspace:GetChildren() do\nif inst.Name ~= \"DummyCharacter\" then\ninst.Hu|\nend\nend";
        expected = false;
    }
    SUBCASE("after branch")
    {
        source = "for _, inst in workspace:GetChildren() do\nif inst.Name == \"DummyCharacter\" then end\ninst.Hu|\nend";
        expected = false;
    }
    client->notificationQueue.clear();
    CHECK_EQ(has(complete(source), "HumanoidRootPart"), expected);
    if (expected)
        CHECK(std::any_of(client->notificationQueue.begin(), client->notificationQueue.end(), [](const auto& notification) {
            return notification.first == "$/executor/expand" && notification.second &&
                notification.second->value("debugId", "") == "dummy-character";
        }));
    auto result = check("for _, inst in workspace:GetChildren() do\nif inst.Name == \"DummyCharacter\" then\ninst.Name = \"Renamed\"\ninst[\"Name\"] = \"RenamedAgain\"\nend\nend");
    CHECK_MESSAGE(result.errors.empty(), getErrors(result));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "find_child_filters_character_inside_branch")
{
    auto items = complete(R"(
        for _, player in game.Players:GetPlayers() do
            if player.Character:FindFirstChild("Pal Hair") then
                player.Character["Pal Hair"].Hand|
            end
        end
    )");
    CHECK(has(items, "Handle"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "find_child_narrowing_does_not_escape_branch")
{
    auto items = complete(R"(
        for _, player in game.Players:GetPlayers() do
            if player.Character:FindFirstChild("Pal Hair") then
                print(player.Character)
            end
            player.Character.|
        end
    )");
    CHECK(has(items, "HumanoidRootPart"));
    CHECK_FALSE(has(items, "Pal Hair"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "child_and_query_collections_keep_precise_instances")
{
    std::string method = "GetChildren()";
    SUBCASE("children") {}
    SUBCASE("query") { method = "QueryDescendants(\"Model\")"; }
    auto items = complete("for _, character in game.Models:" + method + " do\ncharacter.|\nend");
    CHECK(has(items, "HumanoidRootPart"));
    CHECK_FALSE(has(items, "Pal Hair"));
    CHECK_FALSE(has(items, "Cap"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "descendant_collection_filters_by_child_presence")
{
    auto items = complete(R"(
        for _, object in game.Models:GetDescendants() do
            if object:FindFirstChild("Pal Hair") then
                object["Pal Hair"].Hand|
            end
        end
    )");
    CHECK(has(items, "Handle"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "query_name_keeps_known_matches_with_unrelated_incomplete_branches")
{
    loadSourcemap(R"({"name":"Game","className":"DataModel","children":[
        {"name":"Workspace","className":"Workspace","debugId":"dummy-workspace","children":[
            {"name":"KeyObtain","className":"Model","debugId":"dummy-key","childrenComplete":false,
                "children":[{"name":"Hitbox","className":"Part"}]},
            {"name":"Other","className":"Folder","childrenComplete":false}
        ]}
    ]})");
    auto items = complete("for _, key in workspace:QueryDescendants(\"#KeyObtain\") do\nkey.|\nend");
    CHECK(has(items, "Hitbox"));
    CHECK(std::any_of(client->notificationQueue.begin(), client->notificationQueue.end(), [](const auto& notification) {
        return notification.first == "$/executor/expand" && notification.second &&
            notification.second->value("debugId", "") == "dummy-workspace" &&
            notification.second->value("selector", "") == "#KeyObtain";
    }));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "query_name_requests_unloaded_matches")
{
    loadSourcemap(R"({"name":"Game","className":"DataModel","children":[
        {"name":"Workspace","className":"Workspace","debugId":"dummy-workspace","childrenComplete":false}
    ]})");
    auto items = complete("for _, key in workspace:QueryDescendants(\"#KeyObtain\") do\nkey.|\nend");
    CHECK_FALSE(has(items, "Hitbox"));
    CHECK(std::any_of(client->notificationQueue.begin(), client->notificationQueue.end(), [](const auto& notification) {
        return notification.first == "$/executor/expand" && notification.second &&
            notification.second->value("debugId", "") == "dummy-workspace" &&
            notification.second->value("selector", "") == "#KeyObtain";
    }));
    loadSourcemap(R"({"name":"Game","className":"DataModel","children":[
        {"name":"Workspace","className":"Workspace","debugId":"dummy-workspace","children":[
            {"name":"Rooms","className":"Folder","childrenComplete":false,"children":[
                {"name":"KeyObtain","className":"Model","children":[{"name":"Hitbox","className":"Part"}]}
            ]}
        ]}
    ]})");
    items = complete("for _, key in workspace:QueryDescendants(\"#KeyObtain\") do\nkey.|\nend");
    CHECK(has(items, "Hitbox"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "query_selector_filters_the_live_instances")
{
    auto items = complete(R"luau(
        for _, character in game.Models:QueryDescendants("Model:has(> Accessory#Cap)") do
            character.|
        end
    )luau");
    CHECK(has(items, "Cap"));
    CHECK(has(items, "HumanoidRootPart"));
    CHECK_FALSE(has(items, "Pal Hair"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "collection_character_reference_updates_after_respawn")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    CHECK(platform->handleNotification("$/executor/update", json{{"diffs", json::array({
        {{"type", "character"}, {"debugId", "player-one"}, {"characterDebugId", "character-two"}}
    })}}));
    auto items = complete(R"(
        for _, player in game.Players:GetPlayers() do
            player.Character.|
        end
    )");
    CHECK(has(items, "Cap"));
    CHECK_FALSE(has(items, "Pal Hair"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "query_unknown_alternatives_do_not_exclude_instances")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    CHECK(matchesSourcemapSelector(**platform->rootSourceNode->findChild("Models"), "Player, .UnknownTag", workspace.frontend.globals));
    CHECK(matchesSourcemapSelector(**platform->rootSourceNode->findChild("Models"), "Folder:has(> Model#Absent, Model#DummyOne)",
        workspace.frontend.globals));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "collection_completion_expands_each_character")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    auto models = *platform->rootSourceNode->findChild("Models");
    for (auto character : models->children)
        character->childrenComplete = false;
    platform->updateSourcemapTypes(true);
    client->notificationQueue.clear();
    std::string expression = "player.Character.|";
    SUBCASE("dot") {}
    SUBCASE("lookup") { expression = "player.Character:FindFirstChild(\"|\")"; }
    complete("for _, player in game.Players:GetPlayers() do\n" + expression + "\nend");
    std::unordered_set<std::string> expanded;
    for (const auto& [method, params] : client->notificationQueue)
        if (method == "$/executor/expand" && params)
            expanded.insert(params->value("debugId", ""));
    CHECK(expanded.count("character-one"));
    CHECK(expanded.count("character-two"));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "query_selector_filters_ancestor_relationships")
{
    std::string selector = "Model > Accessory#Cap";
    SUBCASE("direct") {}
    SUBCASE("recursive") { selector = "Folder >> Accessory#Cap"; }
    auto items = complete("for _, accessory in game.Models:QueryDescendants(\"" + selector + "\") do\naccessory.|\nend");
    CHECK(has(items, "Grip"));
    CHECK_FALSE(has(items, "Handle"));
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    auto models = *platform->rootSourceNode->findChild("Models");
    auto cap = *models->children[1]->findChild("Cap");
    CHECK_FALSE(matchesSourcemapSelector(*cap, "Player >> Accessory#Cap", workspace.frontend.globals));
    CHECK_FALSE(matchesSourcemapSelector(*cap, "DataModel > Accessory#Cap", workspace.frontend.globals));
}

TEST_CASE_FIXTURE(InstanceCollectionFixture, "collection_inference_can_be_toggled_without_restarting")
{
    CHECK(ClientCompletionConfiguration{}.inferInstanceCollections);
    CHECK(json::object().get<ClientCompletionConfiguration>().inferInstanceCollections);
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    const std::string source = "for _, player in game.Players:GetPlayers() do\nplayer.Character.|\nend";
    client->globalConfig.completion.inferInstanceCollections = false;
    platform->setupWithConfiguration(client->globalConfig);
    CHECK_FALSE(has(complete(source), "HumanoidRootPart"));
    client->globalConfig.completion.inferInstanceCollections = true;
    platform->setupWithConfiguration(client->globalConfig);
    CHECK(has(complete(source), "HumanoidRootPart"));
}



TEST_CASE_FIXTURE(Fixture, "script_context_resolution_respects_file_path_suffixes")
{
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform);

    loadSourcemap(SOURCEMAP_FOR_RUN_CONTEXT_AUTO_IMPORTS);
    REQUIRE(platform->rootSourceNode);
    auto root = platform->rootSourceNode;

    // RunContext-style client script: Script class + .client.luau suffix -> Client
    auto replicatedStorage = root->findChild("ReplicatedStorage");
    REQUIRE(replicatedStorage);
    auto features = (*replicatedStorage)->findChild("Features");
    REQUIRE(features);
    auto mainScript = (*features)->findChild("main");
    REQUIRE(mainScript);
    CHECK_EQ((*mainScript)->scriptContext, ScriptContext::Client);

    // RunContext-style server script: Script class + .server.luau suffix -> Server
    auto bootScript = (*features)->findChild("boot");
    REQUIRE(bootScript);
    CHECK_EQ((*bootScript)->scriptContext, ScriptContext::Server);

    // A folder synced from init.client.luau: the suffix is on the init file
    auto widget = (*features)->findChild("Widget");
    REQUIRE(widget);
    CHECK_EQ((*widget)->scriptContext, ScriptContext::Client);

    // No suffix: class name fallback is preserved
    auto workspaceNode = root->findChild("Workspace");
    REQUIRE(workspaceNode);
    auto legacyScript = (*workspaceNode)->findChild("LegacyScript");
    REQUIRE(legacyScript);
    CHECK_EQ((*legacyScript)->scriptContext, ScriptContext::Server);

    // LocalScript: unconditionally Client (class invariant, suffix never consulted)
    auto localScript = (*workspaceNode)->findChild("MyLocalScript");
    REQUIRE(localScript);
    CHECK_EQ((*localScript)->scriptContext, ScriptContext::Client);

    // ModuleScript still inherits from its container
    auto sharedModule = (*replicatedStorage)->findChild("SharedModule");
    REQUIRE(sharedModule);
    CHECK_EQ((*sharedModule)->scriptContext, ScriptContext::Shared);
}

TEST_SUITE_END();
