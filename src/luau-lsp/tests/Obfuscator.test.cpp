#include "doctest.h"
#include "Fixture.h"
#include "LSP/DocumentationParser.hpp"
#include "LSP/Obfuscator.hpp"

namespace
{
std::vector<lsp::Diagnostic> validate(Fixture& fixture, ObfuscatorType type, const std::string& source)
{
    fixture.parse(source);
    TextDocument document(Uri(), "luau", 0, source);
    return getObfuscatorDiagnostics(type, *fixture.sourceModule, document);
}

bool hasCode(const std::vector<lsp::Diagnostic>& diagnostics, const std::string& code)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [&](const lsp::Diagnostic& diagnostic)
        { return diagnostic.code && std::get<std::string>(*diagnostic.code) == code; });
}
} // namespace

TEST_SUITE_BEGIN("Obfuscator");

TEST_CASE_FIXTURE(Fixture, "Luraph 14 validates expression placement and nested guards")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV14, R"(
LPH_JIT(function() end)
local fn = LPH_NO_VIRTUALIZE(function()
    return LPH_ENCSTR("secret")
end)
)");
    CHECK(hasCode(diagnostics, "obfuscator/expression-required"));
    CHECK(hasCode(diagnostics, "obfuscator/no-virtualize-nesting"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 14 allows directly nested JIT wrappers")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV14, R"(
local max = LPH_JIT_MAX(function()
    return LPH_JIT_MAX(function() end)
end)
local mixed = LPH_JIT(function()
    return LPH_JIT_MAX(function() end)
end)
)");
    CHECK(!hasCode(diagnostics, "obfuscator/direct-nesting"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 assume accepts numeric expressions and exposes completion")
{
    for (auto type : {ObfuscatorType::LuraphV15, ObfuscatorType::LuarmorV15})
    {
        CAPTURE(type);
        loadDefinition("@obfuscator-assume", getObfuscatorDefinitions(type));
        const std::string source = R"(
local game = { PlaceId = 123456789 }
local function someResult(): number return 42 end
LPH_ASSUME(game.PlaceId, 123456789)
LPH_ASSUME(someResult(), 0xABCDEF)
local value: number = LPH_ASSUME(someResult(), -42)
)";
        CHECK(validate(*this, type, source).empty());
        auto result = check(source);
        CHECK_MESSAGE(result.errors.empty(), getErrors(result));
        CHECK(hasCode(validate(*this, type, "LPH_ASSUME(1)"), "obfuscator/arity"));
    }

    auto document = newDocument("assume.luau", "LPH_ASS");
    lsp::CompletionParams params;
    params.textDocument = {document};
    params.position = {0, 7};
    auto completions = workspace.completion(params, nullptr);
    auto item = std::find_if(completions.begin(), completions.end(), [](const auto& completion) { return completion.label == "LPH_ASSUME"; });
    REQUIRE(item != completions.end());
    REQUIRE(item->documentation);
    CHECK(item->documentation->value.find("Snapshots a numeric expression") != std::string::npos);
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 assume rejects non-numeric arguments")
{
    loadDefinition("@obfuscator-assume", getObfuscatorDefinitions(ObfuscatorType::LuraphV15));
    auto result = check(R"(
LPH_ASSUME(1, true)
LPH_ASSUME("x", 1)
)");
    CHECK_EQ(result.errors.size(), 2);
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 validates attribute placement and VM compatibility")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
local function f()
    print("before")
    LPH_ATTRIBUTES(VM(NONE), ERROR_HANDLING(true), TRANSFORM(CONTROL_FLOW))
end
)");
    CHECK(hasCode(diagnostics, "obfuscator/attribute-placement"));
    CHECK(hasCode(diagnostics, "obfuscator/attribute-vm"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 allows virtualized closures inside VM NONE")
{
    auto overridden = validate(*this, ObfuscatorType::LuraphV15, R"(
local function outer()
    LPH_ATTRIBUTES(VM(NONE), TRANSFORM(CONTROL_FLOW))
    return function()
        LPH_ATTRIBUTES(VM(OPAL), ERROR_HANDLING(true))
        local values = LPH_STACKALLOC(4, 1)
        return values
    end
end
)");
    CHECK(!hasCode(overridden, "obfuscator/attribute-vm"));
    CHECK(!hasCode(overridden, "obfuscator/stackalloc-vm"));

    auto inherited = validate(*this, ObfuscatorType::LuraphV15, R"(
local function outer()
    LPH_ATTRIBUTES(VM(NONE))
    return function()
        local values = LPH_STACKALLOC(4, 1)
        return values
    end
end
)");
    CHECK(hasCode(inherited, "obfuscator/stackalloc-vm"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 accepts documented first-statement attributes")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
if not LPH_OBFUSCATED then
    LPH_ATTRIBUTES = function(...) return ... end
    LPH_ENCSTR = function(...) return ... end
end
LPH_ATTRIBUTES(VM(NONE), TRANSFORM(EXTRACT(GLOBALS, CONSTANTS), CONTROL_FLOW, REWRITE_NAMECALLS))
local encrypted = LPH_ENCSTR("secret")
)");
    CHECK(diagnostics.empty());
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 validates NO_UPVALUES")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
local captured = 1
local function f()
    LPH_ATTRIBUTES(NO_UPVALUES)
    return captured
end
)");
    CHECK(hasCode(diagnostics, "obfuscator/no-upvalues"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 validates prechecks and stack allocations")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
local captured = 1
local result = LPH_PRECHECK(function()
    return captured
end, "wrong")

LPH_STACKALLOC(4, 2)
)");
    CHECK(hasCode(diagnostics, "obfuscator/statement-required"));
    CHECK(hasCode(diagnostics, "obfuscator/precheck-upvalue"));
    CHECK(hasCode(diagnostics, "obfuscator/precheck-key"));
    CHECK(hasCode(diagnostics, "obfuscator/stackalloc-assignment"));
    CHECK(hasCode(diagnostics, "obfuscator/stackalloc-index"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 accepts documented prechecks and stack allocations")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
if not LPH_OBFUSCATED then
    LPH_PRECHECK = function(...) return ... end
    LPH_STACKALLOC = function(...) return ... end
end
LPH_PRECHECK(function()
    return 42
end, { 42, -1 })

local values = LPH_STACKALLOC(64, 1)
values[1] = "ok"
values:clear()
)");
    CHECK(diagnostics.empty());
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 validates exact encryption arity and keys")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
local a = LPH_ENCSTR("secret", 12)
local b = LPH_ENCBUF("secret", "bad-key", getKey())
)");
    CHECK(hasCode(diagnostics, "obfuscator/arity"));
    CHECK(hasCode(diagnostics, "obfuscator/encryption-key"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 validates attribute scopes")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV15, R"(
LPH_ATTRIBUTES(UNROLL())
for i = 1, 4 do
    LPH_ATTRIBUTES(VM(NONE))
end
)");
    CHECK(hasCode(diagnostics, "obfuscator/attribute-scope"));
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 allows only UNROLL on numeric loops")
{
    auto valid = validate(*this, ObfuscatorType::LuraphV15, R"(
for i = 1, 4 do
    LPH_ATTRIBUTES(UNROLL(true))
end
)");
    CHECK(!hasCode(valid, "obfuscator/attribute-scope"));

    auto invalid = validate(*this, ObfuscatorType::LuraphV15, R"(
for i = 1, 4 do
    LPH_ATTRIBUTES(VM(NONE))
end
)");
    CHECK(hasCode(invalid, "obfuscator/attribute-scope"));

    auto conditional = validate(*this, ObfuscatorType::LuraphV15, R"(
if enabled then
    LPH_ATTRIBUTES(VM(OPAL))
end
)");
    CHECK(hasCode(conditional, "obfuscator/attribute-placement"));
}

TEST_CASE_FIXTURE(Fixture, "provider definitions expose selected globals")
{
    CHECK(getObfuscatorDefinitions(ObfuscatorType::None).empty());
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Wynfuscate).find("WYNF_ENC_STRING") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Ironbrew1).find("IB_NO_VIRTUALIZE") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Moonveil).find("MV_CFF") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Luarmor).find("LRM_IsUserPremium") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::LuarmorV15).find("LPH_ATTRIBUTES") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::LuarmorV15).find("LPH_JIT_MAX") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Luaprot).find("LP_SESSION_COUNT") != std::string::npos);
}

TEST_CASE_FIXTURE(Fixture, "all provider definitions load")
{
    for (auto type : {ObfuscatorType::LuraphV14, ObfuscatorType::LuraphV15, ObfuscatorType::Wynfuscate, ObfuscatorType::Ironbrew1,
             ObfuscatorType::Moonveil, ObfuscatorType::Luarmor, ObfuscatorType::LuarmorV15, ObfuscatorType::Luaprot})
        loadDefinition("@obfuscator-test-" + std::to_string(static_cast<int>(type)), getObfuscatorDefinitions(type));
}

TEST_CASE_FIXTURE(Fixture, "LuaProt validates documented constant macros")
{
    auto diagnostics = validate(*this, ObfuscatorType::Luaprot, R"(
local reason = "test"
LP_BLACKLIST(reason)
local captured = true
local init = LP_INIT(function()
    print(captured)
end)
LP_VMIFY(function() end)
)");
    CHECK(hasCode(diagnostics, "obfuscator/constant-argument"));
    CHECK(hasCode(diagnostics, "obfuscator/init-upvalue"));
    CHECK(hasCode(diagnostics, "obfuscator/statement-required"));
    CHECK(hasCode(diagnostics, "obfuscator/expression-required"));
}

TEST_CASE_FIXTURE(Fixture, "LuaProt includes Luraph 14 globals")
{
    auto diagnostics = validate(*this, ObfuscatorType::Luaprot, R"(
if LPH_OBFUSCATED then
    print(LPH_LINE)
end
local protected = LPH_JIT_MAX(function() end)
)");
    CHECK(!hasCode(diagnostics, "obfuscator/reserved-name"));
}

TEST_CASE_FIXTURE(Fixture, "LuaProt storage results may be discarded")
{
    auto diagnostics = validate(*this, ObfuscatorType::Luaprot, R"(
LP_SAVE_VALUE("enabled", true, true)
LP_GET_VALUE("enabled")
LP_DELETE_VALUE("enabled")
LP_LIST_INDEXES()
)");
    CHECK(!hasCode(diagnostics, "obfuscator/expression-required"));
}

TEST_CASE_FIXTURE(Fixture, "provider definitions retain hover comments")
{
    loadDefinition("@obfuscator-doc-test", getObfuscatorDefinitions(ObfuscatorType::LuraphV15));
    auto document = newDocument("obfuscator-doc.luau", "local values = LPH_STACKALLOC(4)");
    lsp::HoverParams params;
    params.textDocument = {document};
    params.position = {0, 20};
    auto result = workspace.hover(params, nullptr);
    REQUIRE(result);
    CHECK_MESSAGE(result->contents.value.find("Allocates a fixed-size stack-backed array") != std::string::npos, result->contents.value);

    for (const auto& example : {std::pair{"LPH_ENCSTR", "Encrypts a string constant"}, {"LPH_STRENC", "Alias for `LPH_ENCSTR`"}})
    {
        const auto name = example.first;
        const auto expected = example.second;
        CAPTURE(name);
        document = newDocument(std::string(name) + ".luau", std::string(name) + "(\"x\")");
        params.textDocument = {document};
        params.position = {0, 3};
        result = workspace.hover(params, nullptr);
        REQUIRE(result);
        CHECK_MESSAGE(result->contents.value.find(expected) != std::string::npos, result->contents.value);

        lsp::SignatureHelpParams signatureParams;
        signatureParams.textDocument = {document};
        signatureParams.position = {0, 11};
        auto signatures = workspace.signatureHelp(signatureParams, nullptr);
        REQUIRE(signatures);
        REQUIRE_EQ(signatures->signatures.size(), 2);
        for (const auto& signature : signatures->signatures)
        {
            REQUIRE(signature.documentation);
            CHECK_MESSAGE(signature.documentation->value.find(expected) != std::string::npos, signature.documentation->value);
        }

        lsp::CompletionParams completionParams;
        completionParams.textDocument = {document};
        completionParams.position = {0, 3};
        auto completions = workspace.completion(completionParams, nullptr);
        auto item = std::find_if(completions.begin(), completions.end(), [&](const auto& completion) { return completion.label == name; });
        REQUIRE(item != completions.end());
        REQUIRE(item->documentation);
        CHECK_MESSAGE(item->documentation->value.find(expected) != std::string::npos, item->documentation->value);
    }
}

TEST_CASE_FIXTURE(Fixture, "Luraph 15 stack allocations expose proxy methods")
{
    loadDefinition("@obfuscator-stackalloc-test", getObfuscatorDefinitions(ObfuscatorType::LuraphV15));
    auto result = check(R"(
        local values = LPH_STACKALLOC(64)
        values[1] = 1
        values[64] = 64
        values[math.random(1, 64)] = 0
        assert(#values == 64)
        local packed = values:pack()
        values:clear(1, 4)
        local first, second = values:unpack(1, 2)
        local count: number = packed.n
    )");
    CHECK_MESSAGE(result.errors.empty(), getErrors(result));
}

TEST_CASE_FIXTURE(Fixture, "Luarmor init is a statement returning no value")
{
    auto diagnostics = validate(*this, ObfuscatorType::Luarmor, R"(
if LPH_OBFUSCATED == nil then
    LRM_INIT_SCRIPT = function(...) return ... end
end
LRM_INIT_SCRIPT(function()
    local key = "key"
end)
)");
    CHECK(!hasCode(diagnostics, "obfuscator/expression-required"));
    CHECK(!hasCode(diagnostics, "obfuscator/luarmor-yield"));
}

TEST_CASE_FIXTURE(Fixture, "Luarmor v15 accepts attributes and legacy wrappers")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuarmorV15, R"(
local modern = function()
    LPH_ATTRIBUTES(VM(OPAL), PRESET(BALANCED))
end
local legacy = LPH_JIT_MAX(function() end)
LRM_INIT_SCRIPT(function() end)
)");
    CHECK(diagnostics.empty());
}

TEST_CASE_FIXTURE(Fixture, "does not require runtime stubs")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV14, "local fn = LPH_NO_VIRTUALIZE(function() end)");
    CHECK(!hasCode(diagnostics, "obfuscator/missing-stub"));
    CHECK(!hasCode(diagnostics, "obfuscator/unguarded-stub"));
}

TEST_SUITE_END();
