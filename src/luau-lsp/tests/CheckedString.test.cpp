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
    CHECK_EQ(extracted->source.size(), source.size());
    CHECK(extracted->source.find("local player = game") != std::string::npos);
    CHECK(extracted->source.find("--!check") == std::string::npos);
    CHECK(extracted->source.compare(0, 2, "--") == 0);
    CHECK(extracted->source.rfind("--") != std::string::npos);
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

TEST_SUITE_END();
