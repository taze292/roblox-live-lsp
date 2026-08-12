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

TEST_CASE_FIXTURE(Fixture, "provider definitions expose selected globals")
{
    CHECK(getObfuscatorDefinitions(ObfuscatorType::None).empty());
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Wynfuscate).find("WYNF_ENC_STRING") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Ironbrew1).find("IB_NO_VIRTUALIZE") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Moonveil).find("MV_CFF") != std::string::npos);
    CHECK(getObfuscatorDefinitions(ObfuscatorType::Luarmor).find("LRM_IsUserPremium") != std::string::npos);
}

TEST_CASE_FIXTURE(Fixture, "all provider definitions load")
{
    for (auto type : {ObfuscatorType::LuraphV14, ObfuscatorType::LuraphV15, ObfuscatorType::Wynfuscate, ObfuscatorType::Ironbrew1,
             ObfuscatorType::Moonveil, ObfuscatorType::Luarmor})
        loadDefinition("@obfuscator-test-" + std::to_string(static_cast<int>(type)), getObfuscatorDefinitions(type));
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
    CHECK_MESSAGE(result->contents.value.find("Allocates a fixed number of VM registers") != std::string::npos, result->contents.value);
}

TEST_CASE_FIXTURE(Fixture, "reports macros without runtime stubs")
{
    auto diagnostics = validate(*this, ObfuscatorType::LuraphV14, "local fn = LPH_NO_VIRTUALIZE(function() end)");
    CHECK(hasCode(diagnostics, "obfuscator/missing-stub"));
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

TEST_CASE_FIXTURE(Fixture, "accepts common runtime stub forms")
{
    auto direct = validate(*this, ObfuscatorType::LuraphV14, R"(
function LPH_NO_VIRTUALIZE(...) return ... end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(hasCode(direct, "obfuscator/unguarded-stub"));
    CHECK(hasCode(direct, "obfuscator/missing-stub"));

    auto environment = validate(*this, ObfuscatorType::LuraphV14, R"(
getgenv().LPH_NO_VIRTUALIZE = function(...) return ... end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(hasCode(environment, "obfuscator/unguarded-stub"));
    CHECK(hasCode(environment, "obfuscator/missing-stub"));

    auto guarded = validate(*this, ObfuscatorType::LuraphV14, R"(
if not LPH_OBFUSCATED then
    LPH_NO_VIRTUALIZE = function(...) return ... end
end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(guarded, "obfuscator/missing-stub"));

    auto nilGuarded = validate(*this, ObfuscatorType::LuraphV14, R"(
if LPH_OBFUSCATED == nil then
    getgenv().LPH_NO_VIRTUALIZE = function(...) return ... end
end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(nilGuarded, "obfuscator/missing-stub"));
    CHECK(!hasCode(nilGuarded, "obfuscator/unguarded-stub"));

    auto reversedNilGuarded = validate(*this, ObfuscatorType::LuraphV14, R"(
if nil == LPH_OBFUSCATED then
    LPH_NO_VIRTUALIZE = function(...) return ... end
end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(reversedNilGuarded, "obfuscator/missing-stub"));

    auto falseGuarded = validate(*this, ObfuscatorType::LuraphV14, R"(
if LPH_OBFUSCATED == false then
    LPH_NO_VIRTUALIZE = function(...) return ... end
end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(falseGuarded, "obfuscator/missing-stub"));

    auto reversedFalseGuarded = validate(*this, ObfuscatorType::LuraphV14, R"(
if false == LPH_OBFUSCATED then
    getgenv().LPH_NO_VIRTUALIZE = function(...) return ... end
end
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(reversedFalseGuarded, "obfuscator/missing-stub"));

    auto loaded = validate(*this, ObfuscatorType::LuraphV14, R"(
loadstring([[
    function LPH_NO_VIRTUALIZE(...) return ... end
]])()
local fn = LPH_NO_VIRTUALIZE(function() end)
)");
    CHECK(!hasCode(loaded, "obfuscator/missing-stub"));
}

TEST_SUITE_END();
