#include "doctest.h"
#include "Fixture.h"
#include "LSP/CheckedString.hpp"

#include <algorithm>

TEST_SUITE_BEGIN("CheckedString");

TEST_CASE("checked_long_string_becomes_position_preserving_luau")
{
    std::string source = R"luau(run_on_actor(actor, [[
--!check
local player = game
]])luau";
    auto extracted = extractCheckedStringSource(source);

    REQUIRE(extracted);
    CHECK_EQ(std::count(extracted->source.begin(), extracted->source.end(), '\n'), std::count(source.begin(), source.end(), '\n'));
    CHECK(extracted->source.find("local player = game") != std::string::npos);
    CHECK(extracted->source.find("--!check") == std::string::npos);
    CHECK(extracted->source.find("run_on_actor(actor, (((function(...)") == 0);
    CHECK(extracted->source.find("end) :: any) :: string)") != std::string::npos);
}

TEST_CASE_FIXTURE(Fixture, "checked_string_preserves_string_binding_and_inner_scope")
{
    auto uri = newDocument("source.luau", R"luau(--!strict
local Source = [[
--!check
local Source = 42
print(Source)
return Source
]]
loadstring(Source)
local another = [=[
--!check
local Source = false
print(Source)
]=]
loadstring(another)
)luau");
    auto diagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{uri}}, nullptr);
    for (const auto& diagnostic : diagnostics.items)
        INFO(diagnostic.message);
    CHECK(diagnostics.items.empty());
}

TEST_CASE_FIXTURE(Fixture, "checked_long_string_has_luau_completion")
{
    auto [source, marker] = sourceWithMarker(R"luau(run_on_actor(actor, [[
--!check
local player = Instance.new("Part")
player.An|
]])luau");
    auto uri = newDocument("checked.luau", source);

    lsp::CompletionParams params;
    params.textDocument = lsp::TextDocumentIdentifier{uri};
    params.position = marker;
    auto items = workspace.completion(params, nullptr);

    CHECK(std::any_of(items.begin(), items.end(), [](const lsp::CompletionItem& item) {
        return item.label == "Anchored";
    }));
}

TEST_CASE_FIXTURE(Fixture, "ordinary_long_string_remains_a_string")
{
    auto uri = newDocument("ordinary.luau", "local source = [[local nope = Instance.new(\\\"Part\\\")]]");
    auto document = workspace.fileResolver.getTextDocument(uri);

    REQUIRE(document);
    CHECK_EQ(document->getText(), "local source = [[local nope = Instance.new(\\\"Part\\\")]]");
}

TEST_CASE_FIXTURE(Fixture, "checked_formatted_string_ignores_format_specifiers")
{
    loadDefinition("checked-actor", "declare actor: any\ndeclare function run_on_actor(actor: any, source: string): ()");
    auto uri = newDocument("formatted-checked.luau", R"luau(--!strict
run_on_actor(actor, ([[
--!check
local raw: number = %s
local quoted: string = %q
local padded: number = %04d
local size = 3
local modulo = 10 % size
local compact = 10%size
print(raw, quoted, padded, modulo, compact)
]]):format("5", "hello", 4))
)luau");

    auto diagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{uri}}, nullptr);
    std::string firstMessage = diagnostics.items.empty() ? "" : diagnostics.items.front().message;
    CHECK_MESSAGE(diagnostics.items.empty(), firstMessage);

    auto exact = newDocument("formatted-checked-exact.luau", R"luau(--!strict
local source = [[
--!check

local _value = %q
]]:format("abc")
print(source)
)luau");
    auto exactDiagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{exact}}, nullptr);
    std::string exactMessage = exactDiagnostics.items.empty() ? "" : exactDiagnostics.items.front().message;
    CHECK_MESSAGE(exactDiagnostics.items.empty(), exactMessage);
}

TEST_CASE_FIXTURE(Fixture, "checked_string_keeps_outer_local_uses")
{
    loadDefinition("@extra", "declare function getdeletedactors(): { any }");
    auto uri = newDocument("actor.luau", R"luau(local Actor = getdeletedactors()[1]
local Unused = 1
runonactor(Actor, [[
--!check
local OnDetect = filtergc("function", { Name = "onDetect" }, true)
hookfunction(OnDetect, function() end)
]]))luau");

    auto diagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{uri}}, nullptr);
    CHECK(std::none_of(diagnostics.items.begin(), diagnostics.items.end(), [](const lsp::Diagnostic& diagnostic) {
        return diagnostic.code == std::variant<std::string, int>{7} && diagnostic.range.start.line == 0;
    }));
    CHECK(std::any_of(diagnostics.items.begin(), diagnostics.items.end(), [](const lsp::Diagnostic& diagnostic) {
        return diagnostic.code == std::variant<std::string, int>{7} && diagnostic.range.start.line == 1;
    }));
}

TEST_CASE_FIXTURE(Fixture, "checked_string_maps_diagnostics_inside_and_after_closing_delimiter")
{
    auto uri = newDocument("checked-ranges.luau", R"luau(--!strict
local Source = [[
--!check
local value: number = "bad"
print(value)
]]; local outside: number = "bad"
print(Source, outside)
)luau");
    auto diagnostics = workspace.documentDiagnostics(lsp::DocumentDiagnosticParams{{uri}}, nullptr);
    REQUIRE_EQ(diagnostics.items.size(), 2);
    for (const auto& diagnostic : diagnostics.items)
    {
        CAPTURE(diagnostic.range.start.line);
        CAPTURE(diagnostic.range.start.character);
        CAPTURE(diagnostic.message);
        CHECK(((diagnostic.range.start.line == 3 && diagnostic.range.start.character == (FFlag::LuauSolverV2 ? 22 : 0)) ||
            (diagnostic.range.start.line == 5 && diagnostic.range.start.character == (FFlag::LuauSolverV2 ? 28 : 4))));
    }
}

TEST_SUITE_END();
