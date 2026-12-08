#include "doctest.h"
#include "Fixture.h"
#include "Luau/BuiltinDefinitions.h"
#include "Platform/RobloxPlatform.hpp"
#include "LSP/Completion.hpp"

struct FindLibraryIndex final : Luau::AstVisitor
{
    Luau::AstExprIndexName* node = nullptr;
    bool visit(Luau::AstExprIndexName* index) override
    {
        if (index->index == "Library")
            node = index;
        return true;
    }
};

TEST_SUITE_BEGIN("SelectorParser");

TEST_CASE("parse_selector_simple_class")
{
    auto result = parseClassNamesFromSelector("BasePart");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "BasePart");
}

TEST_CASE("parse_selector_tag_only")
{
    auto result = parseClassNamesFromSelector(".Tag");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_name_only")
{
    auto result = parseClassNamesFromSelector("#MyName");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_property_only")
{
    auto result = parseClassNamesFromSelector("[Anchored = true]");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_attribute_only")
{
    auto result = parseClassNamesFromSelector("[$FuelCapacity]");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_compound_class_tag")
{
    auto result = parseClassNamesFromSelector("BasePart.Tag");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "BasePart");
}

TEST_CASE("parse_selector_compound_class_property")
{
    auto result = parseClassNamesFromSelector("MeshPart[Anchored = false]");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "MeshPart");
}

TEST_CASE("parse_selector_descendant_combinator")
{
    auto result = parseClassNamesFromSelector("Model >> BasePart");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "BasePart");
}

TEST_CASE("parse_selector_child_combinator")
{
    auto result = parseClassNamesFromSelector("Model > Part");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_leading_child_combinator")
{
    auto result = parseClassNamesFromSelector("> Part");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_grouping_two")
{
    auto result = parseClassNamesFromSelector("Part, TextLabel");
    REQUIRE(result.size() == 2);
    CHECK(result[0] == "Part");
    CHECK(result[1] == "TextLabel");
}

TEST_CASE("parse_selector_grouping_three")
{
    auto result = parseClassNamesFromSelector("Part, TextLabel, BasePart");
    REQUIRE(result.size() == 3);
    CHECK(result[0] == "Part");
    CHECK(result[1] == "TextLabel");
    CHECK(result[2] == "BasePart");
}

TEST_CASE("parse_selector_grouping_mixed")
{
    auto result = parseClassNamesFromSelector("Part, .Tag");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_not_pseudo")
{
    auto result = parseClassNamesFromSelector(":not(Part)");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_class_with_not")
{
    auto result = parseClassNamesFromSelector("BasePart:not(Part)");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "BasePart");
}

TEST_CASE("parse_selector_class_with_has")
{
    auto result = parseClassNamesFromSelector("MeshPart:has(> .SwordPart)");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "MeshPart");
}

TEST_CASE("parse_selector_ignores_nested_has_class")
{
    auto result = parseClassNamesFromSelector("Model#Car:has(> VehicleSeat[Disabled = false]:not(.Broken)):has(> #Test)");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Model");
}

TEST_CASE("parse_selector_has_only")
{
    auto result = parseClassNamesFromSelector(":has(Tool)");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_complex_chain")
{
    auto result = parseClassNamesFromSelector("Model >> BasePart:not(Part)");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "BasePart");
}

TEST_CASE("parse_selector_combinator_rhs_no_class")
{
    auto result = parseClassNamesFromSelector("Model >> [$OnFire = true]");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_combinator_rhs_tag")
{
    auto result = parseClassNamesFromSelector("Model > .SwordPart");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_combinator_rhs_name")
{
    auto result = parseClassNamesFromSelector("Model >> #RedTree");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_empty_string")
{
    auto result = parseClassNamesFromSelector("");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_whitespace_only")
{
    auto result = parseClassNamesFromSelector("  ");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_nested_not_in_has")
{
    auto result = parseClassNamesFromSelector("Part:has(:not(.Tag))");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_unbalanced_open_paren")
{
    auto result = parseClassNamesFromSelector(":not(Part");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_unbalanced_close_paren")
{
    auto result = parseClassNamesFromSelector("Part)");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_double_comma")
{
    auto result = parseClassNamesFromSelector("Part,,TextLabel");
    REQUIRE(result.size() == 2);
    CHECK(result[0] == "Part");
    CHECK(result[1] == "TextLabel");
}

TEST_CASE("parse_selector_trailing_comma")
{
    auto result = parseClassNamesFromSelector("Part,");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_leading_comma")
{
    auto result = parseClassNamesFromSelector(",Part");
    REQUIRE(result.size() == 1);
    CHECK(result[0] == "Part");
}

TEST_CASE("parse_selector_bare_combinator")
{
    auto result = parseClassNamesFromSelector(">>");
    CHECK(result.empty());
}

TEST_CASE("parse_selector_special_chars_only")
{
    auto result = parseClassNamesFromSelector("...");
    CHECK(result.empty());
}

TEST_SUITE_END();

TEST_SUITE_BEGIN("MagicFunctions");

TEST_CASE_FIXTURE(Fixture, "clonefunction preserves overloads and rejects non-functions")
{
    loadDefinition("executor-clone", R"(
        declare function clonefunction<A..., R...>(callback: (A...) -> R...): (A...) -> R...
    )");
    auto result = check(R"(
        local Functions = { Info = clonefunction(debug.info) }
        local function inspect(Thread: thread?, PhysicalLevel: number)
            if Thread then
                return Functions.Info(Thread, PhysicalLevel, "f")
            else
                return Functions.Info(PhysicalLevel, "f")
            end
        end
        local cloned = clonefunction(function(value: number): string return tostring(value) end)
        local text: string = cloned(42)
    )");
    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    auto uri = newDocument("clone-invalid.luau", "clonefunction(42)");
    auto invalid = workspace.frontend.check(workspace.fileResolver.getModuleName(uri));
    CHECK_FALSE(invalid.errors.empty());
}

TEST_CASE_FIXTURE(Fixture, "instance_new")
{
    auto result = check(R"(
        local x = Instance.new("Part")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("x")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "get_service")
{
    auto result = check(R"(
        local ReplicatedStorage = game:GetService("ReplicatedStorage")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("ReplicatedStorage")) == "ReplicatedStorage");
}

TEST_CASE_FIXTURE(Fixture, "get_service_unknown_service")
{
    auto result = check(R"(
        local ReplicatedStorage = game:GetService("Unknown")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Invalid service name 'Unknown'");
}

TEST_CASE_FIXTURE(Fixture, "instance_is_a")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")
        assert(x:IsA("TextLabel"))
        local y = x
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "TextLabel");
}

TEST_CASE_FIXTURE(Fixture, "instance_is_a_unknown_class")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:IsA("unknown_class")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Unknown type 'unknown_class'");
}

TEST_CASE_FIXTURE(Fixture, "instance_clone")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:Clone()
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "instance_from_existing")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = Instance.fromExisting(x)
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "Part");
}

TEST_CASE_FIXTURE(Fixture, "find_first_x_which_is_a")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")

        local a = x:FindFirstChildWhichIsA("TextLabel")
        local b = x:FindFirstChildOfClass("TextLabel")
        local c = x:FindFirstAncestorWhichIsA("TextLabel")
        local d = x:FindFirstAncestorOfClass("TextLabel")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("a")) == "TextLabel?");
    CHECK(Luau::toString(requireType("b")) == "TextLabel?");
    CHECK(Luau::toString(requireType("c")) == "TextLabel?");
    CHECK(Luau::toString(requireType("d")) == "TextLabel?");
}

TEST_CASE_FIXTURE(Fixture, "get_property_changed_signal")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:GetPropertyChangedSignal("Anchored")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
}

TEST_CASE_FIXTURE(Fixture, "get_property_changed_signal_unknown_property")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:GetPropertyChangedSignal("unknown")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Key 'unknown' not found in external type 'Part'");
}

TEST_CASE_FIXTURE(Fixture, "enum_is_a")
{
    auto result = check(R"(
        local x: EnumItem = Enum.HumanoidRigType.R15
        assert(x:IsA("HumanoidRigType"))
        local y = x
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "Enum.HumanoidRigType");
}

TEST_CASE_FIXTURE(Fixture, "enum_is_a_unknown_enum")
{
    auto result = check(R"(
        local x = Enum.HumanoidRigType.R15
        local y = x:IsA("unknown")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Unknown type 'unknown'");
}

TEST_CASE_FIXTURE(Fixture, "typeof_refines_for_instance")
{
    auto result = check(R"(
        local obj: unknown = game
        assert(typeof(obj) == "Instance")
        local realObj = obj
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("realObj")) == "Instance");
}

TEST_CASE_FIXTURE(Fixture, "is_property_modified")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:IsPropertyModified("Anchored")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
}

TEST_CASE_FIXTURE(Fixture, "is_property_modified_unknown_property")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:IsPropertyModified("unknown")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Key 'unknown' not found in external type 'Part'");
}

TEST_CASE_FIXTURE(Fixture, "reset_property_to_default")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:ResetPropertyToDefault("Anchored")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
}

TEST_CASE_FIXTURE(Fixture, "reset_property_to_default_unknown_property")
{
    auto result = check(R"(
        local x = Instance.new("Part")
        local y = x:ResetPropertyToDefault("unknown")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Key 'unknown' not found in external type 'Part'");
}

TEST_CASE_FIXTURE(Fixture, "query_descendants_no_class")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")
        local y = x:QueryDescendants(".Tag")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "{Instance}");
}

TEST_CASE_FIXTURE(Fixture, "query_descendants_single_class")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")
        local y = x:QueryDescendants("BasePart")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "{BasePart}");
}

TEST_CASE_FIXTURE(Fixture, "query_descendants_multiple_classes")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")
        local y = x:QueryDescendants("Part, TextLabel")
    )");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK(Luau::toString(requireType("y")) == "{Part | TextLabel}");
}

TEST_CASE_FIXTURE(Fixture, "query_descendants_unknown_class")
{
    auto result = check(R"(
        local x: Instance = Instance.new("Part")
        local y = x:QueryDescendants("UnknownClass")
    )");

    LUAU_LSP_REQUIRE_ERROR_COUNT(1, result);
    CHECK(toString(result.errors[0]) == "Unknown type 'UnknownClass'");
}

TEST_CASE_FIXTURE(Fixture, "query_descendants_infers_name_and_direct_named_children")
{
    auto result = check(R"luau(
        local matches = game:QueryDescendants("BasePart#Car:has(> Part#Test)")
        for _, car in matches do
            local name: "Car" = car.Name
            local anchored: boolean = car.Test.Anchored
        end
    )luau");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
}

TEST_CASE_FIXTURE(Fixture, "remote loadstring requests constant concatenated URL")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    client->notificationQueue.clear();

    auto result = check(R"luau(
        local game = { HttpGet = function(_self, _url: string): string return "" end }
        local repo = "https://example.com/"
        local loader = loadstring(game:HttpGet(repo .. "Library.lua"))
    )luau");

    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    auto request = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(request != client->notificationQueue.end());
    REQUIRE(request->second);
    CHECK((*request->second)["url"] == "https://example.com/Library.lua");

    client->notificationQueue.clear();
    auto requestUri = newDocument("request.luau", R"luau(
        local request = function(_options: any) return { Body = "" } end
        local syn = { request = request }
        local loader = loadstring(syn.request({
            Url = "https://example.com/posted.lua",
            Method = "POST",
            Body = "payload",
            Headers = { Authorization = "test" },
        }).Body)
    )luau");
    workspace.frontend.check(workspace.fileResolver.getModuleName(requestUri));
    auto posted = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(posted != client->notificationQueue.end());
    REQUIRE(posted->second);
    CHECK((*posted->second)["method"] == "POST");
    CHECK((*posted->second)["body"] == "payload");
    CHECK((*posted->second)["headers"]["Authorization"] == "test");
}

TEST_CASE_FIXTURE(Fixture, "remote loadstring uses each cyclic module's URL bindings")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    client->notificationQueue.clear();
    tempDir.touch_child("first.luau");
    tempDir.touch_child("second.luau");

    auto first = newDocument("first.luau", R"luau(
        local other = require("./second")
        local game = { HttpGet = function(_self, _url: string): string return "" end }
        local url = "https://example.com/first.lua"
        local loader = loadstring(game:HttpGet(url))
        return { other = other, loader = loader }
    )luau");
    newDocument("second.luau", R"luau(
        local other = require("./first")
        local game = { HttpGet = function(_self, _url: string): string return "" end }
        local url = "https://example.com/second.lua"
        local loader = loadstring(game:HttpGet(url))
        return { other = other, loader = loader }
    )luau");
    auto checked = workspace.frontend.check(workspace.fileResolver.getModuleName(first));
    std::string details;
    for (const auto& error : checked.errors)
        details += Luau::toString(error) + "\n";
    for (const auto& notification : client->notificationQueue)
        if (notification.first == "$/remoteTypes/fetch" && notification.second)
            details += notification.second->dump() + "\n";
    INFO(details);
    for (const auto* url : {"https://example.com/first.lua", "https://example.com/second.lua"})
    {
        CAPTURE(std::string(url));
        CHECK(std::any_of(client->notificationQueue.begin(), client->notificationQueue.end(), [&](const auto& notification)
            { return notification.first == "$/remoteTypes/fetch" && notification.second && (*notification.second)["url"] == url; }));
    }
}

TEST_CASE_FIXTURE(Fixture, "nested remote loadstring waits for its returned field")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    client->notificationQueue.clear();

    const std::string outerUrl = "https://example.com/module.lua";
    const std::string fakeGame = "local game = { HttpGet = function(_self, _url: string): string return \"\" end }\n";
    check(fakeGame + "local options = loadstring(game:HttpGet(\"" + outerUrl + "\"))()");
    auto outerFetch = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(outerFetch != client->notificationQueue.end());
    const std::string outerId = (*outerFetch->second)["id"];

    auto remote = newDocument("remote.luau", R"luau(
        local game = { HttpGet = function(_self, _url: string): string return "" end }
        local repo = "https://example.com/"
        local Library = loadstring(game:HttpGet(repo .. "Library.lua"))()
        local result = { Test = 5, Library = Library }
        local selected = result.Library
        return result
    )luau");
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform);
    CHECK(platform->handleNotification("$/remoteTypes/cacheReady", json{{"id", outerId}, {"path", remote.fsPath()}}));
    client->notificationQueue.clear();
    workspace.checkStrict(workspace.fileResolver.getModuleName(remote), nullptr, true);
    auto sourceModule = workspace.frontend.getSourceModule(workspace.fileResolver.getModuleName(remote));
    auto checkedModule = workspace.getModule(workspace.fileResolver.getModuleName(remote), true);
    auto textDocument = workspace.fileResolver.getTextDocument(remote);
    REQUIRE(sourceModule);
    REQUIRE(checkedModule);
    REQUIRE(textDocument);
    FindLibraryIndex finder;
    sourceModule->root->visit(&finder);
    REQUIRE(finder.node);
    std::vector<lsp::CompletionItem> completions{{"Library"}};
    platform->handleCompletion(*textDocument, *sourceModule, *checkedModule, {finder.node}, Luau::AutocompleteContext::Property,
        finder.node->location.end, completions);
    REQUIRE(completions[0].command);
    CHECK(completions[0].command->command == "luau-lsp.activateRemoteType");
    CHECK(std::none_of(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; }));

    REQUIRE(completions[0].command->arguments.size() == 1);
    CHECK(platform->handleNotification("$/remoteTypes/activate", json{{"id", completions[0].command->arguments[0]}}));
    auto nestedFetch = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(nestedFetch != client->notificationQueue.end());
    CHECK((*nestedFetch->second)["url"] == "https://example.com/Library.lua");
}

TEST_CASE_FIXTURE(Fixture, "generic callback calls preserve literal arguments")
{
    loadDefinition("executor", R"(
        declare filtergc:
            ((kind: "table", options: {}, one: true) -> { marker: number }?) &
            ((kind: "table", options: {}, one: false?) -> {{ marker: number }}) &
            ((kind: "function", options: {}, one: true) -> (() -> ())?) &
            ((kind: "function", options: {}, one: false?) -> {() -> ()})
        declare task: {
            spawn: <A..., R...>(callback: thread | (A...) -> R..., A...) -> thread,
            defer: <A..., R...>(callback: thread | (A...) -> R..., A...) -> thread,
            delay: <A..., R...>(delay: number, callback: thread | (A...) -> R..., A...) -> thread,
        }
    )");
    auto result = check(R"(
        local ok, fn = pcall(filtergc, "function", {}, true)
        local callback: (() -> ())? = fn
        local ok2, values = pcall(filtergc, "table", {}, false)
        local tables: {{ marker: number }} = values
        local function onlyTrue(value: true) end
        local function onlyFalse(value: false) end
        pcall(onlyTrue, true)
        pcall(onlyFalse, false)
        pcall(onlyTrue, ((true)))
        local flag: true = true
        pcall(onlyTrue, flag)
        pcall(function() end)
        local function arguments(): ("function", {}, true)
            return "function", {}, true
        end
        local ok3, forwarded = pcall(filtergc, arguments())
        local forwardedCallback: (() -> ())? = forwarded
        xpcall(onlyTrue, function(err) return err end, true)
        task.spawn(onlyTrue, true)
        task.defer(onlyFalse, false)
        task.delay(0, onlyTrue, true)
        local spawn = task.spawn
        spawn(function(value: true, kind: "function") end, true, "function")
        local function identity<T>(value: T): T return value end
        local mutable = identity(true)
        mutable = false
    )");
    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    CHECK_EQ(Luau::toString(requireType("fn")), "(() -> ())?");
    CHECK_EQ(Luau::toString(requireType("values")), "{{ marker: number }}");
    auto invalidUri = newDocument("Invalid", R"(
        local function onlyTrue(value: true) end
        pcall(onlyTrue, false)
        task.spawn(onlyTrue, false)
    )");
    auto invalid = workspace.frontend.check(workspace.fileResolver.getModuleName(invalidUri));
    CHECK_EQ(invalid.errors.size(), 2);
}

TEST_CASE_FIXTURE(Fixture, "environment members complete globals and preserve runtime definitions")
{
    loadDefinition("executor", R"(
        export type RobloxEnvironment = { game: any, print: any, debug: { info: typeof(debug.info), traceback: typeof(debug.traceback) } }
        declare function getgenv(): { [string]: any }
        declare function getrenv(): { [string]: any }
        declare function hookfunction(callback: () -> (), replacement: () -> ()): () -> ()
        declare debug: { getconstant: (any, number) -> any } & typeof(debug)
    )");
    auto document = newDocument("environment-members.luau", "");
    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{document};
    size_t completionIndex = 0;
    auto complete = [&](const std::string& source) {
        document = newDocument("environment-members-" + std::to_string(completionIndex++) + ".luau", source);
        params.textDocument = lsp::TextDocumentIdentifier{document};
        params.position = {static_cast<size_t>(std::count(source.begin(), source.end(), '\n')), source.size() - source.rfind('\n') - 1};
        return workspace.completion(params, nullptr);
    };
    auto has = [](const auto& items, const std::string& name) {
        return std::any_of(items.begin(), items.end(), [&](const auto& item) { return item.label == name; });
    };
    auto items = complete("getgenv().hook");
    CHECK(has(items, "hookfunction"));
    items = complete("local Hidden = true\ngetgenv().Hello = 'hello'\ngetgenv().");
    CHECK(has(items, "Hello"));
    CHECK(has(items, "print"));
    CHECK_FALSE(has(items, "Hidden"));
    items = complete("getrenv().");
    CHECK(has(items, "game"));
    CHECK(has(items, "print"));
    CHECK_FALSE(has(items, "hookfunction"));
    items = complete("getrenv().debug.");
    CHECK(has(items, "info"));
    CHECK_FALSE(has(items, "getconstant"));
    items = complete("getgenv().debug.");
    CHECK(has(items, "getconstant"));
    items = complete("local getgenv = function() return { Own = true } end\ngetgenv().");
    CHECK(has(items, "Own"));
    CHECK_FALSE(has(items, "hookfunction"));
    document = newDocument("environment-switch.luau", "getrenv().debug.");
    params.textDocument = lsp::TextDocumentIdentifier{document};
    params.position = {0, 16};
    CHECK_FALSE(has(workspace.completion(params, nullptr), "getconstant"));
    updateDocument(document, "getgenv().debug.");
    CHECK(has(workspace.completion(params, nullptr), "getconstant"));
    updateDocument(document, "local text: string = getgenv().print('hello')");
    CHECK_FALSE(workspace.checkStrict(workspace.fileResolver.getModuleName(document), nullptr, true).errors.empty());
}

TEST_CASE_FIXTURE(Fixture, "getgenv assignments define typed globals without changing local bindings")
{
    loadDefinition("executor", "declare function getgenv(): { [string]: any }");
    auto result = check(R"(
        getgenv().Hello = "top 10 aura"
        getgenv()["Count"] = 3
        getgenv().Count += 1
        getgenv().Greet = function(name: string): string return "Hello " .. name end
        print(Hello)
        local greeting: string = Greet(Hello)
        local count: number = Count
        local Hello = 42
        getgenv().Hello = "updated"
        local localValue: number = Hello
    )");
    LUAU_LSP_REQUIRE_NO_ERRORS(result);
    auto scope = getMainModule()->getModuleScope();
    REQUIRE(scope->lookup(Luau::AstName("Hello")));
    CHECK(Luau::toString(*scope->lookup(Luau::AstName("Hello"))) == "string");
    REQUIRE(scope->lookup(Luau::AstName("Count")));
    CHECK(Luau::toString(*scope->lookup(Luau::AstName("Count"))) == "number");

    auto shadow = newDocument("shadow-getgenv.luau", R"(
        local getgenv = function() return {} :: any end
        getgenv().NotAGlobal = true
        print(NotAGlobal)
    )");
    CHECK_FALSE(workspace.checkStrict(workspace.fileResolver.getModuleName(shadow), nullptr, true).errors.empty());
    auto implicit = newDocument("implicit-global.luau", "MistypedGlobal = 3");
    CHECK_FALSE(workspace.checkStrict(workspace.fileResolver.getModuleName(implicit), nullptr, true).errors.empty());
    auto other = newDocument("other-script.luau", "print(Hello)");
    CHECK_FALSE(workspace.checkStrict(workspace.fileResolver.getModuleName(other), nullptr, true).errors.empty());

    auto doc = newDocument("environment-completion.luau", "getgenv().Settings = { Enabled = true }\nprint(Settings)");
    auto name = workspace.fileResolver.getModuleName(doc);
    LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(name, nullptr, true));
    updateDocument(doc, "getgenv().Settings = { Enabled = true }\nSettings.");
    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{doc};
    params.position = {1, 9};
    auto completions = workspace.completion(params, nullptr);
    CHECK(std::any_of(completions.begin(), completions.end(), [](const auto& item) { return item.label == "Enabled"; }));
    updateDocument(doc, "getgenv().Settings = { Changed = true }\nSettings.");
    completions = workspace.completion(params, nullptr);
    CHECK(std::any_of(completions.begin(), completions.end(), [](const auto& item) { return item.label == "Changed"; }));
    CHECK(std::none_of(completions.begin(), completions.end(), [](const auto& item) { return item.label == "Enabled"; }));
    updateDocument(doc, "print(Settings)");
    CHECK_FALSE(workspace.checkStrict(name, nullptr, true).errors.empty());
}

TEST_CASE_FIXTURE(Fixture, "getgenv assignments are not reported as globals shadowed by locals")
{
    loadDefinition("executor", "declare function getgenv(): { [string]: any }");
    auto hasWarning = [](const Luau::CheckResult& result, Luau::LintWarning::Code code)
    {
        return std::any_of(result.lintResult.warnings.begin(), result.lintResult.warnings.end(), [&](const auto& warning) { return warning.code == code; });
    };

    auto doc = newDocument("getgenv-shadow.luau", "local Settings = {}\ngetgenv().Settings = Settings\nprint(Settings)");
    auto result = workspace.checkSimple(workspace.fileResolver.getModuleName(doc), nullptr);
    CHECK_FALSE(hasWarning(result, Luau::LintWarning::Code_LocalShadow));

    auto indexed = newDocument("getgenv-shadow-indexed.luau", "local Settings = {}\ngetgenv()[\"Settings\"] = Settings");
    result = workspace.checkSimple(workspace.fileResolver.getModuleName(indexed), nullptr);
    CHECK_FALSE(hasWarning(result, Luau::LintWarning::Code_LocalShadow));

    auto inFunction = newDocument("getgenv-in-function.luau", "local function setup()\n    getgenv().Settings = {}\nend\nsetup()");
    result = workspace.checkSimple(workspace.fileResolver.getModuleName(inFunction), nullptr);
    CHECK_FALSE(hasWarning(result, Luau::LintWarning::Code_GlobalUsedAsLocal));

    // Lints are active: an ordinary shadowed local still produces the warning
    auto real = newDocument("real-shadow.luau", "local Settings = 1\ndo\n    local Settings = 2\n    print(Settings)\nend\nprint(Settings)");
    result = workspace.checkSimple(workspace.fileResolver.getModuleName(real), nullptr);
    CHECK(hasWarning(result, Luau::LintWarning::Code_LocalShadow));
}

TEST_CASE_FIXTURE(Fixture, "remote loadstring accepts chunk arguments and any return count")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    const std::string prefix = "local game = { HttpGet = function(_self, _url: string): string return \"\" end }\n";
    const std::string load = "loadstring(game:HttpGet(\"http://127.0.0.1:1373/script\"))";
    auto initial = newDocument("request.luau", prefix + load + "({ syncBytecode = false })");
    workspace.frontend.check(workspace.fileResolver.getModuleName(initial));
    auto fetch = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(fetch != client->notificationQueue.end());
    const std::string id = (*fetch->second)["id"];
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform);
    TempDir cache("remote_chunks");
    size_t index = 0;
    for (const auto& [body, use] : std::vector<std::pair<std::string, std::string>>{
             {"local options = ...; assert(type(options) == 'table')", load + "({ syncBytecode = false })"},
             {"return", load + "({})"},
             {"return 42, 'ok'", "local n: number, s: string = " + load + "({})"}})
    {
        auto path = cache.write_child("chunk.client.luau", body);
        CHECK(platform->handleNotification("$/remoteTypes/cacheReady", json{{"id", id}, {"path", path}}));
        auto document = newDocument("chunk-use-" + std::to_string(index++) + ".luau", prefix + use);
        auto name = workspace.fileResolver.getModuleName(document);
        LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkSimple(name, nullptr));
        LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(name, nullptr, true));
        platform->updateSourcemapTypes();
        LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(name, nullptr, true));
    }
}

TEST_CASE_FIXTURE(Fixture, "remote cache outside workspace is registered as a module")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    client->notificationQueue.clear();
    const std::string url = "https://example.com/external.lua";
    const std::string fakeGame = "local game = { HttpGet = function(_self, _url: string): string return \"\" end }\n";
    auto initial = newDocument("external-request.luau", fakeGame + "local value = loadstring(game:HttpGet(\"" + url + "\"))()");
    workspace.frontend.check(workspace.fileResolver.getModuleName(initial));
    auto fetch = std::find_if(client->notificationQueue.begin(), client->notificationQueue.end(),
        [](const auto& notification) { return notification.first == "$/remoteTypes/fetch"; });
    REQUIRE(fetch != client->notificationQueue.end());

    TempDir externalCache("remote_types_external");
    externalCache.write_child(".luaurc", R"({"languageMode":"strict"})");
    const std::string cachedPath = externalCache.write_child(
        "cached.luau", "return function(inputTable, options) options = options or {}; return tostring(inputTable.Field) end");
    auto platform = dynamic_cast<RobloxPlatform*>(workspace.platform.get());
    REQUIRE(platform);
    CHECK(platform->handleNotification(
        "$/remoteTypes/cacheReady", json{{"id", (*fetch->second)["id"]}, {"path", cachedPath}}));

    auto resolved = newDocument("external-resolved.luau",
        fakeGame + "local value = loadstring(game:HttpGet(\"" + url + "\"))()\nlocal stringValue: string = value({ Field = 42 }, {})");
    auto result = workspace.frontend.check(workspace.fileResolver.getModuleName(resolved));
    LUAU_LSP_REQUIRE_NO_ERRORS(result);

    const auto resolvedName = workspace.fileResolver.getModuleName(resolved);
    auto autocompleteResult = workspace.checkStrict(resolvedName, nullptr, true);
    LUAU_LSP_REQUIRE_NO_ERRORS(autocompleteResult);
    auto autocompleteModule = workspace.getModule(resolvedName, true);
    REQUIRE(autocompleteModule);
    auto value = getType(autocompleteModule, "value");
    REQUIRE(value);
    CHECK_MESSAGE(Luau::is<Luau::FunctionType>(Luau::follow(*value)), Luau::toString(*value));

    platform->updateSourcemapTypes();
    LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkSimple(resolvedName, nullptr));
    LUAU_LSP_REQUIRE_NO_ERRORS(workspace.checkStrict(resolvedName, nullptr, true));

    auto invalid = newDocument(
        "external-invalid.luau", fakeGame + "local value = loadstring(game:HttpGet(\"" + url + "\"))()\n"
                                      "local _graphValue: number = diagnosticGraphMarker\nvalue(nil, {})");
    Luau::addGlobalBinding(
        workspace.frontend.globals, "diagnosticGraphMarker", workspace.frontend.globals.builtinTypes->numberType, "@test");
    Luau::addGlobalBinding(workspace.frontend.globalsForAutocomplete, "diagnosticGraphMarker",
        workspace.frontend.globalsForAutocomplete.builtinTypes->stringType, "@test");
    workspace.frontend.markDirty(workspace.fileResolver.getModuleName(invalid));
    auto invalidDiagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{invalid}}, nullptr);
    CHECK_EQ(invalidDiagnostics.items.size(), 1);

    auto invalidNonstrict = newDocument("external-invalid-nonstrict.luau",
        "--!nonstrict\n" + fakeGame + "local value = loadstring(game:HttpGet(\"" + url + "\"))()\nvalue(nil, {})");
    const auto invalidNonstrictName = workspace.fileResolver.getModuleName(invalidNonstrict);
    auto invalidNonstrictDiagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{invalidNonstrict}}, nullptr);
    REQUIRE(workspace.frontend.getSourceModule(invalidNonstrictName));
    CHECK(workspace.frontend.getSourceModule(invalidNonstrictName)->mode == Luau::Mode::Nonstrict);
    CHECK_EQ(invalidNonstrictDiagnostics.items.size(), 1);
}

TEST_CASE_FIXTURE(Fixture, "remote types do not use the autocomplete graph for unrelated diagnostics")
{
    client->globalConfig.remoteTypes.enabled = true;
    workspace.setupWithConfiguration(client->globalConfig);
    Luau::addGlobalBinding(
        workspace.frontend.globals, "diagnosticGraphMarker", workspace.frontend.globals.builtinTypes->numberType, "@test");
    Luau::addGlobalBinding(workspace.frontend.globalsForAutocomplete, "diagnosticGraphMarker",
        workspace.frontend.globalsForAutocomplete.builtinTypes->stringType, "@test");

    auto document = newDocument("unrelated-diagnostics.luau", "local value: number = diagnosticGraphMarker\nreturn value");
    auto diagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{document}}, nullptr);
    CHECK(diagnostics.items.empty());
}

TEST_SUITE_END();
