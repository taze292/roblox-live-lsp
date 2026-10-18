#include "LSP/Obfuscator.hpp"

#include "Luau/Ast.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_set>

namespace
{
enum class ArgumentKind
{
    Any,
    Function,
    String,
    Number,
};

struct Rule
{
    std::string_view name;
    unsigned minArgs;
    unsigned maxArgs;
    ArgumentKind firstArgument = ArgumentKind::Any;
    bool statement = false;
    bool wrapper = false;
};

constexpr Rule luraph14Rules[] = {
    {"LPH_NO_VIRTUALIZE", 1, 1, ArgumentKind::Function, false, true},
    {"LPH_JIT", 1, 1, ArgumentKind::Function, false, true},
    {"LPH_JIT_MAX", 1, 1, ArgumentKind::Function, false, true},
    {"LPH_NO_UPVALUES", 1, 1, ArgumentKind::Function, false, true},
    {"LPH_ENCSTR", 1, 1, ArgumentKind::String},
    {"LPH_STRENC", 1, 1, ArgumentKind::String},
    {"LPH_ENCNUM", 1, 1, ArgumentKind::Number},
    {"LPH_NUMENC", 1, 1, ArgumentKind::Number},
    {"LPH_ENCFUNC", 1, 1, ArgumentKind::Function, false, true},
    {"LPH_CRASH", 0, 0, ArgumentKind::Any, true},
};

constexpr Rule luraph15Rules[] = {
    {"LPH_ASSUME", 2, 2, ArgumentKind::Any, true},
    {"LPH_ENCSTR", 1, 3, ArgumentKind::String}, {"LPH_STRENC", 1, 3, ArgumentKind::String},
    {"LPH_ENCBUF", 1, 3, ArgumentKind::String}, {"LPH_BUFENC", 1, 3, ArgumentKind::String},
    {"LPH_ENCNUM", 1, 2, ArgumentKind::Number}, {"LPH_NUMENC", 1, 2, ArgumentKind::Number},
    {"LPH_CRASH", 0, 32, ArgumentKind::Any, true}, {"LPH_STACKALLOC", 1, 2, ArgumentKind::Number},
    {"LPH_PRECHECK", 2, 2, ArgumentKind::Function, true}, {"LPH_REWRITE", 1, 2},
    {"LPH_ATTRIBUTES", 1, 32, ArgumentKind::Any, true},
};

constexpr Rule wynfuscateRules[] = {
    {"WYNF_NO_VIRTUALIZE", 1, 1, ArgumentKind::Function, false, true}, {"WYNF_JIT", 1, 1, ArgumentKind::Function, false, true},
    {"WYNF_JIT_MAX", 1, 1, ArgumentKind::Function, false, true}, {"WYNF_INLINE", 1, 1, ArgumentKind::Function, false, true},
    {"WYNF_NO_UPVALUES", 1, 1, ArgumentKind::Function, false, true}, {"WYNF_ENC_STRING", 1, 1, ArgumentKind::String},
    {"WYNF_ENC_NUM", 1, 1, ArgumentKind::Number}, {"WYNF_ENC_FUNC", 1, 2, ArgumentKind::Function, false, true},
    {"WYNF_ENC_FUNC_SEED", 1, 1, ArgumentKind::Function, false, true}, {"WYNF_GET_RNG_SEED", 0, 0},
    {"WYNF_SECURE_CALL", 1, 32, ArgumentKind::Function}, {"WYNF_SECURE_CALLBACK", 1, 1, ArgumentKind::Function},
    {"WYNF_CRASH", 0, 0, ArgumentKind::Any, true}, {"WYNF_IS_CALLER_WYNFUSCATE", 0, 0},
    {"WYNF_BEGIN_CLIENT_LINES", 0, 0, ArgumentKind::Any, true},
};

constexpr Rule ironbrewRules[] = {
    {"IB_NO_VIRTUALIZE", 1, 1, ArgumentKind::Function, false, true}, {"IB_INLINE", 1, 1, ArgumentKind::Function, false, true},
    {"IB_ENCSTR", 1, 1, ArgumentKind::String}, {"IB_CRASH", 0, 0, ArgumentKind::Any, true},
};

constexpr Rule moonveilRules[] = {
    {"MV_VM", 1, 1, ArgumentKind::Function, false, true}, {"MV_CFF", 1, 4, ArgumentKind::Function, false, true},
    {"MV_ENC_FUNC", 3, 3, ArgumentKind::Function}, {"MV_ENC_STR", 3, 3, ArgumentKind::String}, {"MV_INDEX_TO_NUM", 1, 1},
    {"MV_CRASH", 0, 0, ArgumentKind::Any, true}, {"MV_OMIT", 1, 1, ArgumentKind::Function, false, true},
    {"MV_INLINE", 1, 1, ArgumentKind::Function, false, true}, {"MV_COMPRESS", 1, 1},
};

constexpr Rule luarmorRules[] = {{"LRM_INIT_SCRIPT", 1, 1, ArgumentKind::Function, true}};

constexpr Rule luaprotRules[] = {
    {"LP_BLACKLIST", 1, 1, ArgumentKind::String, true}, {"LP_INIT", 1, 1, ArgumentKind::Function, true},
    {"LP_VMIFY", 1, 1, ArgumentKind::Function, false, true}, {"LP_ENCSTR", 1, 1, ArgumentKind::String},
    {"LP_SAVE_VALUE", 2, 3, ArgumentKind::String, true}, {"LP_GET_VALUE", 1, 1, ArgumentKind::String, true},
    {"LP_DELETE_VALUE", 1, 1, ArgumentKind::String, true}, {"LP_SECURE_REQUEST", 1, 1, ArgumentKind::Any, true},
    {"LP_LIST_INDEXES", 0, 0, ArgumentKind::Any, true},
};

struct Rules
{
    const Rule* begin = nullptr;
    const Rule* end = nullptr;
};

template<size_t N>
constexpr Rules rules(const Rule (&items)[N])
{
    return {items, items + N};
}

Rules rulesFor(ObfuscatorType type)
{
    switch (type)
    {
    case ObfuscatorType::LuraphV14:
    case ObfuscatorType::Luarmor:
    case ObfuscatorType::Luaprot:
        return rules(luraph14Rules);
    case ObfuscatorType::LuraphV15:
    case ObfuscatorType::LuarmorV15:
        return rules(luraph15Rules);
    case ObfuscatorType::Wynfuscate:
        return rules(wynfuscateRules);
    case ObfuscatorType::Ironbrew1:
        return rules(ironbrewRules);
    case ObfuscatorType::Moonveil:
        return rules(moonveilRules);
    default:
        return {};
    }
}

const Rule* findRule(Rules rules, std::string_view name)
{
    for (auto it = rules.begin; it != rules.end; ++it)
        if (it->name == name)
            return it;
    return nullptr;
}

std::string_view globalName(const Luau::AstExpr* expression)
{
    if (auto global = expression->as<Luau::AstExprGlobal>())
        return global->name.value;
    return {};
}

bool startsWith(std::string_view value, std::string_view prefix)
{
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

bool isNumber(const Luau::AstExpr* expression)
{
    return expression->is<Luau::AstExprConstantNumber>() || expression->is<Luau::AstExprConstantInteger>();
}

bool matches(ArgumentKind kind, const Luau::AstExpr* expression)
{
    switch (kind)
    {
    case ArgumentKind::Function:
        return expression->is<Luau::AstExprFunction>() || expression->is<Luau::AstExprCall>();
    case ArgumentKind::String:
        return expression->is<Luau::AstExprConstantString>();
    case ArgumentKind::Number:
        return isNumber(expression);
    default:
        return true;
    }
}

const char* kindName(ArgumentKind kind)
{
    switch (kind)
    {
    case ArgumentKind::Function:
        return "a constant function";
    case ArgumentKind::String:
        return "a string literal";
    case ArgumentKind::Number:
        return "a number literal";
    default:
        return "a value";
    }
}

class Collector : public Luau::AstVisitor
{
public:
    std::vector<Luau::AstExprCall*> calls;
    std::vector<Luau::AstExprGlobal*> globals;
    std::vector<Luau::AstStatExpr*> expressionStatements;
    std::vector<Luau::AstStatBlock*> blocks;
    std::vector<Luau::AstExprFunction*> functions;
    std::vector<Luau::AstStatFor*> numericLoops;
    std::vector<Luau::AstLocal*> locals;
    std::vector<Luau::AstExprLocal*> localExpressions;
    std::vector<Luau::AstStatLocal*> localStatements;

    bool visit(Luau::AstExprCall* node) override
    {
        calls.push_back(node);
        return true;
    }
    bool visit(Luau::AstExprGlobal* node) override
    {
        globals.push_back(node);
        return true;
    }
    bool visit(Luau::AstStatExpr* node) override
    {
        expressionStatements.push_back(node);
        return true;
    }
    bool visit(Luau::AstStatBlock* node) override
    {
        blocks.push_back(node);
        return true;
    }
    bool visit(Luau::AstExprFunction* node) override
    {
        functions.push_back(node);
        for (auto arg : node->args)
            locals.push_back(arg);
        if (node->self)
            locals.push_back(node->self);
        return true;
    }
    bool visit(Luau::AstStatFor* node) override
    {
        numericLoops.push_back(node);
        locals.push_back(node->var);
        return true;
    }
    bool visit(Luau::AstStatLocal* node) override
    {
        locals.insert(locals.end(), node->vars.begin(), node->vars.end());
        localStatements.push_back(node);
        return true;
    }
    bool visit(Luau::AstExprLocal* node) override
    {
        localExpressions.push_back(node);
        return true;
    }
    bool visit(Luau::AstStatLocalFunction* node) override
    {
        locals.push_back(node->name);
        return true;
    }
};

bool isNotObfuscatedGuard(const Luau::AstExpr* condition, std::string_view obfuscatedValue)
{
    auto unary = condition->as<Luau::AstExprUnary>();
    if (unary && unary->op == Luau::AstExprUnary::Op::Not && globalName(unary->expr) == obfuscatedValue)
        return true;

    auto binary = condition->as<Luau::AstExprBinary>();
    if (!binary || binary->op != Luau::AstExprBinary::CompareEq)
        return false;
    auto isFalseOrNil = [](const Luau::AstExpr* expression)
    {
        if (expression->is<Luau::AstExprConstantNil>())
            return true;
        auto boolean = expression->as<Luau::AstExprConstantBool>();
        return boolean && !boolean->value;
    };
    return (globalName(binary->left) == obfuscatedValue && isFalseOrNil(binary->right)) ||
           (isFalseOrNil(binary->left) && globalName(binary->right) == obfuscatedValue);
}


bool isExpressionStatement(const Collector& collector, const Luau::AstExprCall* call)
{
    return std::any_of(collector.expressionStatements.begin(), collector.expressionStatements.end(),
        [&](auto statement) { return statement->expr == call; });
}

bool isObfuscatorStubGuard(const Luau::AstStat* statement)
{
    auto ifStatement = statement->as<Luau::AstStatIf>();
    if (!ifStatement)
        return false;
    return isNotObfuscatedGuard(ifStatement->condition, "LPH_OBFUSCATED") || isNotObfuscatedGuard(ifStatement->condition, "WYNF_OBFUSCATED") ||
           isNotObfuscatedGuard(ifStatement->condition, "IB_OBFUSCATED") || isNotObfuscatedGuard(ifStatement->condition, "MV_OBFUSCATED");
}

bool isFirstStatementOf(const Luau::AstExprCall* call, const Luau::AstStatBlock* block)
{
    for (auto statement : block->body)
    {
        if (isObfuscatorStubGuard(statement))
            continue;
        if (auto expression = statement->as<Luau::AstStatExpr>())
            return expression->expr == call;
        return false;
    }
    return false;
}

lsp::Diagnostic diagnostic(const TextDocument& document, const Luau::Location& location, std::string code, std::string message)
{
    lsp::Diagnostic result;
    result.range = document.convertLocation(location);
    result.severity = lsp::DiagnosticSeverity::Error;
    result.source = "obfuscator";
    result.code = std::move(code);
    result.message = std::move(message);
    return result;
}

bool isKnownValue(ObfuscatorType type, std::string_view name)
{
    if (type == ObfuscatorType::LuraphV14 || type == ObfuscatorType::Luarmor || type == ObfuscatorType::LuarmorV15 || type == ObfuscatorType::Luaprot)
        return name == "LPH_OBFUSCATED" || name == "LPH_LINE";
    if (type == ObfuscatorType::LuraphV15)
        return name == "LPH_OBFUSCATED" || name == "LPH_LINE";
    if (type == ObfuscatorType::Wynfuscate)
        return name == "WYNF_OBFUSCATED" || name == "WYNF_LINE";
    if (type == ObfuscatorType::Ironbrew1)
        return name == "IB_OBFUSCATED" || name == "IB_LINE";
    if (type == ObfuscatorType::Moonveil)
        return name == "MV_OBFUSCATED" || name == "MV_LINE" || name == "LPH_OBFUSCATED" || name == "LPH_LINE";
    return false;
}

bool hasNoArguments(const Luau::AstExprFunction* function)
{
    return !function->args.size && !function->vararg && !function->self;
}

bool functionContainsGlobal(const Luau::AstExprFunction* function, std::string_view name)
{
    Collector nested;
    function->body->visit(&nested);
    return std::any_of(nested.globals.begin(), nested.globals.end(), [&](auto global) { return global->name.value == name; });
}

bool functionHasUpvalues(const Luau::AstExprFunction* function)
{
    class UpvalueCollector : public Luau::AstVisitor
    {
    public:
        bool found = false;
        bool visit(Luau::AstExprFunction*) override
        {
            return false;
        }
        bool visit(Luau::AstExprLocal* expression) override
        {
            found |= expression->upvalue;
            return true;
        }
    } nested;
    function->body->visit(&nested);
    return nested.found;
}

bool isIntegerLiteral(const Luau::AstExpr* expression)
{
    if (expression->is<Luau::AstExprConstantInteger>())
        return true;
    if (auto number = expression->as<Luau::AstExprConstantNumber>())
        return std::floor(number->value) == number->value;
    if (auto unary = expression->as<Luau::AstExprUnary>())
        return unary->op == Luau::AstExprUnary::Op::Minus && isIntegerLiteral(unary->expr);
    return false;
}

bool isIntegerKey(const Luau::AstExpr* expression)
{
    if (isIntegerLiteral(expression))
        return true;
    if (auto table = expression->as<Luau::AstExprTable>())
    {
        if (!table->items.size)
            return false;
        for (const auto& item : table->items)
            if (item.kind != Luau::AstExprTable::Item::Kind::List || !isIntegerLiteral(item.value))
                return false;
        return true;
    }
    return false;
}

bool isDirectLocalInitializer(const Collector& collector, const Luau::AstExprCall* call)
{
    for (auto statement : collector.localStatements)
        for (auto value : statement->values)
            if (value == call)
                return statement->vars.size == 1 && statement->values.size == 1;
    return false;
}

bool isBooleanLiteral(const Luau::AstExpr* expression)
{
    return expression->is<Luau::AstExprConstantBool>();
}

bool isValidEncryptionKey(const Luau::AstExpr* expression)
{
    if (isIntegerLiteral(expression))
        return true;
    auto string = expression->as<Luau::AstExprConstantString>();
    if (!string)
        return false;
    std::string_view value(string->value.data, string->value.size);
    if (value.size() == 66 && value.front() == '{' && value.back() == '}')
        value = value.substr(1, 64);
    if (value.size() != 64)
        return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char character) { return std::isxdigit(character); });
}

bool hasVmNone(const Luau::AstExprCall* attributes)
{
    for (auto argument : attributes->args)
        if (auto call = argument->as<Luau::AstExprCall>(); call && globalName(call->func) == "VM" && call->args.size && globalName(call->args.data[0]) == "NONE")
            return true;
    return false;
}

enum class AttributeScope
{
    Invalid,
    File,
    Function,
    NumericLoop,
};

AttributeScope attributeScope(const Collector& collector, const Luau::SourceModule& module, const Luau::AstExprCall* call)
{
    if (isFirstStatementOf(call, module.root))
        return AttributeScope::File;
    for (auto function : collector.functions)
        if (isFirstStatementOf(call, function->body))
            return AttributeScope::Function;
    for (auto loop : collector.numericLoops)
        if (isFirstStatementOf(call, loop->body))
            return AttributeScope::NumericLoop;
    return AttributeScope::Invalid;
}

const Luau::AstStatBlock* attributedBlock(const Collector& collector, const Luau::SourceModule& module, const Luau::AstExprCall* call)
{
    if (isFirstStatementOf(call, module.root))
        return module.root;
    for (auto function : collector.functions)
        if (isFirstStatementOf(call, function->body))
            return function->body;
    for (auto loop : collector.numericLoops)
        if (isFirstStatementOf(call, loop->body))
            return loop->body;
    return nullptr;
}

bool declaresVm(const Luau::AstExprCall* attributes)
{
    for (auto argument : attributes->args)
        if (auto call = argument->as<Luau::AstExprCall>(); call && globalName(call->func) == "VM")
            return true;
    return false;
}

bool effectiveVmNone(const Collector& collector, const Luau::SourceModule& module, const Luau::AstExprCall* attributes)
{
    if (declaresVm(attributes))
        return hasVmNone(attributes);
    auto block = attributedBlock(collector, module, attributes);
    const Luau::AstExprCall* nearest = nullptr;
    const Luau::AstStatBlock* nearestBlock = nullptr;
    for (auto candidate : collector.calls)
    {
        if (candidate == attributes || globalName(candidate->func) != "LPH_ATTRIBUTES")
            continue;
        auto candidateBlock = attributedBlock(collector, module, candidate);
        if (block && candidateBlock && candidateBlock->location.encloses(block->location) &&
            (!nearestBlock || nearestBlock->location.encloses(candidateBlock->location)))
        {
            nearest = candidate;
            nearestBlock = candidateBlock;
        }
    }
    return nearest && effectiveVmNone(collector, module, nearest);
}

const Luau::AstExprCall* attributesFor(const Collector& collector, const Luau::SourceModule& module, const Luau::AstExpr* expression)
{
    const Luau::AstExprCall* nearest = nullptr;
    const Luau::AstStatBlock* nearestBlock = nullptr;
    for (auto candidate : collector.calls)
    {
        if (globalName(candidate->func) != "LPH_ATTRIBUTES")
            continue;
        auto scope = attributeScope(collector, module, candidate);
        if (scope != AttributeScope::File && scope != AttributeScope::Function)
            continue;
        auto block = attributedBlock(collector, module, candidate);
        if (block && block->location.encloses(expression->location) && (!nearestBlock || nearestBlock->location.encloses(block->location)))
        {
            nearest = candidate;
            nearestBlock = block;
        }
    }
    return nearest;
}

void validateLuraph15Attributes(
    std::vector<lsp::Diagnostic>& diagnostics, const Collector& collector, const Luau::SourceModule& module, const TextDocument& document)
{
    static const std::unordered_set<std::string_view> attributes = {
        "ENCRYPT", "VM", "PRESET", "OPTIMIZE", "TRANSFORM", "ERROR_HANDLING", "INLINE", "NO_UPVALUES", "UNROLL"};
    static const std::unordered_set<std::string_view> transforms = {"EXTRACT", "CONTROL_FLOW", "REWRITE_NAMECALLS"};

    for (auto call : collector.calls)
    {
        if (globalName(call->func) != "LPH_ATTRIBUTES")
            continue;
        auto scope = attributeScope(collector, module, call);
        if (scope == AttributeScope::Invalid)
            diagnostics.push_back(diagnostic(document, call->location, "obfuscator/attribute-placement",
                "LPH_ATTRIBUTES must be the first statement of the file, a function, or a numeric loop body"));

        const bool vmNone = effectiveVmNone(collector, module, call);
        for (auto argument : call->args)
        {
            auto attribute = argument->as<Luau::AstExprCall>();
            auto name = attribute ? globalName(attribute->func) : std::string_view{};
            auto valueName = globalName(argument);
            if (!attribute && valueName == "NO_UPVALUES")
            {
                if (scope != AttributeScope::Function)
                    diagnostics.push_back(
                        diagnostic(document, argument->location, "obfuscator/attribute-scope", "NO_UPVALUES is only valid on functions"));
                else
                    for (auto function : collector.functions)
                        if (isFirstStatementOf(call, function->body) && functionHasUpvalues(function))
                            diagnostics.push_back(diagnostic(document, argument->location, "obfuscator/no-upvalues",
                                "NO_UPVALUES requires a function that captures no upvalues"));
                continue;
            }
            if (!attribute || !attributes.count(name))
            {
                diagnostics.push_back(diagnostic(document, argument->location, "obfuscator/unknown-attribute", "Unknown Luraph attribute"));
                continue;
            }
            if (name == "UNROLL" && scope != AttributeScope::NumericLoop)
                diagnostics.push_back(
                    diagnostic(document, attribute->location, "obfuscator/attribute-scope", "UNROLL is only valid on numeric loops"));
            else if (name != "UNROLL" && scope != AttributeScope::Function && scope != AttributeScope::File)
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-scope",
                    std::string(name) + " is not valid on numeric loops"));
            if (name == "VM" && (attribute->args.size != 1 ||
                                    (globalName(attribute->args.data[0]) != "NONE" && globalName(attribute->args.data[0]) != "OPAL" &&
                                        globalName(attribute->args.data[0]) != "ONYX")))
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-argument", "VM expects NONE, OPAL, or ONYX"));
            if (name == "PRESET" && (attribute->args.size != 1 ||
                                        (globalName(attribute->args.data[0]) != "FAST" && globalName(attribute->args.data[0]) != "BALANCED" &&
                                            globalName(attribute->args.data[0]) != "SECURE")))
                diagnostics.push_back(
                    diagnostic(document, attribute->location, "obfuscator/attribute-argument", "PRESET expects FAST, BALANCED, or SECURE"));
            if (name == "ENCRYPT" && (attribute->args.size != 2 || !isValidEncryptionKey(attribute->args.data[0])))
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-argument",
                    "ENCRYPT expects a valid integer or 64-character hexadecimal key and a runtime expression"));
            if (name == "OPTIMIZE" && (attribute->args.size != 1 || !isIntegerLiteral(attribute->args.data[0])))
                diagnostics.push_back(
                    diagnostic(document, attribute->location, "obfuscator/attribute-argument", "OPTIMIZE expects an integer level"));
            if ((name == "INLINE" || name == "UNROLL") && attribute->args.size > 1)
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-argument",
                    std::string(name) + " accepts at most one boolean argument"));
            else if ((name == "INLINE" || name == "UNROLL") && attribute->args.size == 1 && !isBooleanLiteral(attribute->args.data[0]))
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-argument",
                    std::string(name) + " expects a boolean literal"));
            if ((name == "ERROR_HANDLING") && vmNone)
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-vm", "ERROR_HANDLING requires a virtualized VM"));
            if (name == "TRANSFORM" && !vmNone)
                diagnostics.push_back(diagnostic(document, attribute->location, "obfuscator/attribute-vm", "TRANSFORM is only valid with VM(NONE)"));
            if (name == "TRANSFORM")
                for (auto item : attribute->args)
                {
                    auto transform = item->as<Luau::AstExprCall>();
                    auto transformName = transform ? globalName(transform->func) : globalName(item);
                    if (!transforms.count(transformName))
                        diagnostics.push_back(
                            diagnostic(document, item->location, "obfuscator/unknown-transform", "Unknown Luraph AST transformation"));
                    if (transformName == "EXTRACT")
                        for (auto extracted : transform->args)
                            if (globalName(extracted) != "GLOBALS" && globalName(extracted) != "CONSTANTS")
                                diagnostics.push_back(diagnostic(document, extracted->location, "obfuscator/transform-argument",
                                    "EXTRACT accepts only GLOBALS and CONSTANTS"));
                }
        }
    }
}
} // namespace

std::string getObfuscatorDefinitions(ObfuscatorType type)
{
    constexpr std::string_view luraph14 = R"(
--- Excludes a constant function from virtualization. The returned function preserves the callback signature.
declare function LPH_NO_VIRTUALIZE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Prioritizes performance while virtualizing a constant function.
declare function LPH_JIT<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Applies Luraph's highest-performance virtualized function mode.
declare function LPH_JIT_MAX<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Wraps a constant function so the generated function has no upvalues.
declare function LPH_NO_UPVALUES<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Encrypts a constant function while preserving its callable signature.
declare function LPH_ENCFUNC<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Encrypts a string constant. Alias: `LPH_STRENC`.
declare function LPH_ENCSTR(value: string): string
--- Alias for `LPH_ENCSTR`.
declare function LPH_STRENC(value: string): string
--- Encrypts a numeric constant. Alias: `LPH_NUMENC`.
declare function LPH_ENCNUM(value: number): number
--- Alias for `LPH_ENCNUM`.
declare function LPH_NUMENC(value: number): number
--- Securely crashes the protected VM and corrupts its context.
declare function LPH_CRASH(): ()
--- `true` in an obfuscated output and `false` in an unobfuscated shim.
declare LPH_OBFUSCATED: boolean
--- The original source line at the macro location.
declare LPH_LINE: number
)";
    constexpr std::string_view luraph15 = R"(
--- Snapshots a numeric expression as the expected value within the enclosing function and macro scope. Later changes to locals or upvalues are not reflected.
declare function LPH_ASSUME(expression: number, expected: number): number
--- Encrypts a string constant. Pass either only the string, or a compile-time key plus its runtime expression. Alias: `LPH_STRENC`.
declare LPH_ENCSTR: ((toEncrypt: string) -> string) & ((toEncrypt: string, key: (number | string), expression: any) -> string)
--- Alias for `LPH_ENCSTR`.
declare LPH_STRENC: typeof(LPH_ENCSTR)
--- Encrypts a string constant and returns its bytes as a buffer. Alias: `LPH_BUFENC`.
declare LPH_ENCBUF: ((toEncrypt: string) -> buffer) & ((toEncrypt: string, key: (number | string), expression: any) -> buffer)
--- Alias for `LPH_ENCBUF`.
declare LPH_BUFENC: typeof(LPH_ENCBUF)
--- Encrypts a numeric constant, optionally binding it to runtime key expressions. Alias: `LPH_NUMENC`.
declare LPH_ENCNUM: ((toEncrypt: number) -> number) & ((toEncrypt: number, keyTable: { [any]: number }) -> number)
--- Alias for `LPH_ENCNUM`.
declare LPH_NUMENC: typeof(LPH_ENCNUM)
--- Securely crashes the protected VM and corrupts its context.
declare function LPH_CRASH(): ()
type LPHStackAllocation = { [number]: any, pack: (self: LPHStackAllocation, from: number?, to: number?) -> { [number]: any, n: number }, unpack: (self: LPHStackAllocation, from: number?, to: number?) -> ...any, clear: (self: LPHStackAllocation, from: number?, to: number?) -> () }
--- Allocates a fixed-size stack-backed array. `zeroOrOne` selects zero- or one-based indexing.
declare function LPH_STACKALLOC(size: number, zeroOrOne: number?): LPHStackAllocation
--- Runs a parameterless, no-upvalue integrity check in Luraph's loader before decrypting the main bytecode.
declare function LPH_PRECHECK(check: () -> (number | { number }), expectedKey: (number | { number })): ()
--- Rewrites integer and word arithmetic into an equivalent, harder-to-analyze expression.
declare function LPH_REWRITE(expression: number, options: (string | { preset: string?, budget: string?, context: { any }? })?): number
--- Encrypts the attributed function with a compile-time key and runtime decryption expression.
declare function ENCRYPT(key: (number | string), expression: any): ()
--- Selects `NONE`, `OPAL`, or `ONYX` as the VM for the attributed function.
declare function VM(type: NONE | OPAL | ONYX): ()
--- Selects the `FAST`, `BALANCED`, or `SECURE` virtual-machine preset.
declare function PRESET(preset: FAST | BALANCED | SECURE): ()
--- Selects the compiler optimization level for the attributed function.
declare function OPTIMIZE(level: number): ()
--- Applies AST transformations to non-virtualized code.
declare function TRANSFORM(...: ((mode: GLOBALS | CONSTANTS) -> () | CONTROL_FLOW | REWRITE_NAMECALLS)): ()
--- Enables or disables original-line error handling for virtualized code.
declare function ERROR_HANDLING(enabled: boolean): ()
--- Requires the attributed function to be inlined; pass `false` to allow unchecked inlining.
declare function INLINE(checked: boolean): ()
--- Requires the attributed function to capture no upvalues.
declare NO_UPVALUES: any
--- Unrolls the attributed numeric loop when possible.
declare function UNROLL(checked: boolean): ()
--- Extracts selected globals and constants from non-virtualized code.
declare function EXTRACT(mode: GLOBALS | CONSTANTS): ()
type Transform = ((mode: GLOBALS | CONSTANTS) -> ()) | CONTROL_FLOW | REWRITE_NAMECALLS
--- Applies control-flow flattening to non-virtualized code.
type CONTROL_FLOW = any
declare CONTROL_FLOW: CONTROL_FLOW
--- Rewrites namecalls such as `a:b()` into explicit indexed calls.
type REWRITE_NAMECALLS = any
declare REWRITE_NAMECALLS: REWRITE_NAMECALLS
--- Selects global reads for `EXTRACT`.
type GLOBALS = any
declare GLOBALS: GLOBALS
--- Selects constants for `EXTRACT`.
type CONSTANTS = any
declare CONSTANTS: CONSTANTS
--- Disables virtualization for a `VM` attribute.
type NONE = any
declare NONE: NONE
--- Selects Luraph's balanced Opal virtual machine.
type OPAL = any
declare OPAL: OPAL
--- Selects Luraph's security-oriented Onyx virtual machine.
type ONYX = any
declare ONYX: ONYX
--- Selects the low-security, high-performance preset.
type FAST = any
declare FAST: FAST
--- Selects the default balance of performance and security.
type BALANCED = any
declare BALANCED: BALANCED
--- Selects the high-security preset.
type SECURE = any
declare SECURE: SECURE
type Attribute = ((key: (number | string), expression: any) -> ()) | ((type: NONE | OPAL | ONYX) -> ()) | ((preset: FAST | BALANCED | SECURE) -> ()) | ((level: number) -> ()) | ((...Transform) -> ()) | ((enabled: boolean) -> ()) | ((checked: boolean) -> ()) | any
--- Applies attributes to the containing file or function. Numeric loops accept only `UNROLL`.
declare function LPH_ATTRIBUTES(...: Attribute): ()
--- `true` in obfuscated output, allowing unreachable unobfuscated branches to be removed.
declare LPH_OBFUSCATED: boolean
--- The original source line at the macro location.
declare LPH_LINE: number
)";
    constexpr std::string_view wynfuscate = R"(
--- Excludes a constant function from Wynfuscate virtualization.
declare function WYNF_NO_VIRTUALIZE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Virtualizes a function with performance-oriented settings.
declare function WYNF_JIT<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Virtualizes a function with the highest performance-oriented settings.
declare function WYNF_JIT_MAX<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Requires a constant function to be inlined.
declare function WYNF_INLINE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Wraps a constant function so the generated function has no upvalues.
declare function WYNF_NO_UPVALUES<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Encrypts a string constant.
declare function WYNF_ENC_STRING(value: string): string
--- Encrypts a numeric constant.
declare function WYNF_ENC_NUM(value: number): number
--- Encrypts a constant function, optionally using a seed.
declare function WYNF_ENC_FUNC<A..., R...>(callback: (A...) -> R..., seed: any?): (A...) -> R...
--- Encrypts a constant function and exposes its generated seed.
declare function WYNF_ENC_FUNC_SEED<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Returns the current encrypted-function RNG seed.
declare function WYNF_GET_RNG_SEED(): number
--- Calls a function through Wynfuscate's protected call path.
declare function WYNF_SECURE_CALL(...: any): any
--- Wraps a callback for use with Wynfuscate's protected call path.
declare function WYNF_SECURE_CALLBACK<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Securely crashes the protected VM.
declare function WYNF_CRASH(): ()
--- Returns whether the current caller is protected by Wynfuscate.
declare function WYNF_IS_CALLER_WYNFUSCATE(): boolean
--- Marks the beginning of client-visible source-line tracking.
declare function WYNF_BEGIN_CLIENT_LINES(): ()
--- `true` in Wynfuscate-obfuscated output.
declare WYNF_OBFUSCATED: boolean
--- The original source line at the macro location.
declare WYNF_LINE: number
)";
    constexpr std::string_view ironbrew = R"(
--- Excludes a constant function from IronBrew virtualization.
declare function IB_NO_VIRTUALIZE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Requires a constant function to be inlined.
declare function IB_INLINE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Encrypts a string constant.
declare function IB_ENCSTR(value: string): string
--- Securely crashes the protected VM.
declare function IB_CRASH(): ()
--- `true` in IronBrew-obfuscated output.
declare IB_OBFUSCATED: boolean
--- The original source line at the macro location.
declare IB_LINE: number
)";
    constexpr std::string_view moonveil = R"(
--- Virtualizes a constant function with MoonVeil.
declare function MV_VM<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Applies MoonVeil control-flow flattening with optional decomposition and expression-mangling settings.
declare function MV_CFF<A..., R...>(callback: (A...) -> R..., decompose: any?, mangleExpressions: any?, percent: number?): (A...) -> R...
--- Encrypts a constant function using compile-time and runtime keys.
declare function MV_ENC_FUNC<A..., R...>(callback: (A...) -> R..., key: any, runtimeKey: any): (A...) -> R...
--- Encrypts a string using compile-time and runtime keys.
declare function MV_ENC_STR(value: string, key: any, runtimeKey: any): string
--- Replaces an indexable value with MoonVeil's numeric representation.
declare function MV_INDEX_TO_NUM(value: any): number
--- Securely crashes the protected VM.
declare function MV_CRASH(): ()
--- Omits a constant function from MoonVeil protection.
declare function MV_OMIT<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Requires a constant function to be inlined.
declare function MV_INLINE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Compresses a constant value in the protected output.
declare function MV_COMPRESS(value: any): any
--- `true` in MoonVeil-obfuscated output.
declare MV_OBFUSCATED: boolean
--- The original source line at the macro location.
declare MV_LINE: number
)";

    switch (type)
    {
    case ObfuscatorType::LuraphV14:
        return std::string(luraph14);
    case ObfuscatorType::LuraphV15:
        return std::string(luraph15);
    case ObfuscatorType::Wynfuscate:
        return std::string(wynfuscate);
    case ObfuscatorType::Ironbrew1:
        return std::string(ironbrew);
    case ObfuscatorType::Moonveil:
        return std::string(moonveil) + std::string(luraph14);
    case ObfuscatorType::Luarmor:
        return std::string(luraph14) + R"(
--- Initializes a Luarmor script and returns no value. Use it as a statement.
declare function LRM_INIT_SCRIPT(callback: (...any) -> ...any): ()
--- Whether the current Luarmor user has premium access.
declare LRM_IsUserPremium: boolean
--- The Discord account ID linked to the current Luarmor user.
declare LRM_LinkedDiscordID: string
--- The configured Luarmor script name.
declare LRM_ScriptName: string
--- Total recorded executions for the current Luarmor script.
declare LRM_TotalExecutions: number
--- Remaining Luarmor session or key lifetime in seconds.
declare LRM_SecondsLeft: number
--- The note attached to the current Luarmor user.
declare LRM_UserNote: string
--- The configured Luarmor script version.
declare LRM_ScriptVersion: string
)";
    case ObfuscatorType::LuarmorV15:
        return std::string(luraph15) + R"(
--- Legacy Luarmor wrapper translated to Luraph v15 attributes.
declare function LPH_NO_VIRTUALIZE<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Legacy Luarmor wrapper translated to Luraph v15 attributes.
declare function LPH_JIT<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Legacy Luarmor wrapper translated to Luraph v15 attributes.
declare function LPH_JIT_MAX<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Legacy Luarmor wrapper translated to Luraph v15 attributes.
declare function LPH_NO_UPVALUES<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Legacy Luarmor wrapper translated to Luraph v15 attributes.
declare function LPH_ENCFUNC<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Initializes a Luarmor script and returns no value. Use it as a statement.
declare function LRM_INIT_SCRIPT(callback: (...any) -> ...any): ()
--- Whether the current Luarmor user has premium access.
declare LRM_IsUserPremium: boolean
--- The Discord account ID linked to the current Luarmor user.
declare LRM_LinkedDiscordID: string
--- The configured Luarmor script name.
declare LRM_ScriptName: string
--- Total recorded executions for the current Luarmor script.
declare LRM_TotalExecutions: number
--- Remaining Luarmor session or key lifetime in seconds.
declare LRM_SecondsLeft: number
--- The note attached to the current Luarmor user.
declare LRM_UserNote: string
--- The configured Luarmor script version.
declare LRM_ScriptVersion: string
)";
    case ObfuscatorType::Luaprot:
        return std::string(luraph14) + R"(
type LPValue = string | number | boolean
type LPDashboardConnection = { Disconnect: (self: LPDashboardConnection) -> () }
type LPDashboard = { Connect: (self: LPDashboard, id: string, callback: (data: LPValue) -> ()) -> LPDashboardConnection, Fire: (self: LPDashboard, id: string, value: LPValue) -> () }
type LPSecureRequest = { Url: string, Method: string?, Headers: { [string]: string }?, Body: any? }
type LPSecureResponse = { Success: boolean, StatusCode: number, StatusMessage: string, Headers: { [string]: string }, Body: string }
--- Blacklists the current user or HWID with a constant reason.
declare function LP_BLACKLIST(reason: string): ()
--- Runs an upvalue-free constant closure before LuaProt authentication. It returns no value and must be used as a statement.
declare function LP_INIT(callback: () -> ()): ()
--- Virtualizes a constant closure and returns it without invoking it.
declare function LP_VMIFY<A..., R...>(callback: (A...) -> R...): (A...) -> R...
--- Hides a constant string from constant dumps.
declare function LP_ENCSTR(value: string): string
--- LuaProt dashboard component API.
declare LP_DASHBOARD: LPDashboard
--- Saves a string, number, or boolean for the current key or HWID.
declare function LP_SAVE_VALUE(id: string, value: LPValue, overwrite: boolean?): (boolean, string?)
--- Gets a saved value for the current key or HWID.
declare function LP_GET_VALUE(id: string): (boolean, LPValue)
--- Deletes a saved value for the current key or HWID.
declare function LP_DELETE_VALUE(id: string): (boolean, string)
--- Sends an end-to-end encrypted request through LuaProt's proxy.
declare function LP_SECURE_REQUEST(request: LPSecureRequest): LPSecureResponse
--- Lists saved storage indexes for the current key or HWID.
declare function LP_LIST_INDEXES(): (boolean, { string })
--- Discord name linked to the key, or `"unknown"`.
declare LP_DISCORD: string
--- Discord ID linked to the key, or `0`.
declare LP_DISCORD_ID: number
--- Note linked to the key, or an empty string.
declare LP_KEYNOTE: string
--- Total executions for the current user or key.
declare LP_EXECUTIONS: number
--- Total executions for this script.
declare LP_SCRIPT_EXECUTIONS: number
--- User fingerprint supplied by the executor.
declare LP_FINGERPRINT: string
--- Seconds until the key expires, or `0` when it never expires.
declare LP_TIMELEFT: number
--- Whether the user is a whitelisted premium user.
declare LP_PREMIUM: boolean
--- Script name configured on the LuaProt dashboard.
declare LP_SCRIPT_NAME: string
--- Automatically updated script version.
declare LP_SCRIPT_VERSION: string
--- Identifier used by LuaProt's session APIs.
declare LP_SESSION_ID: string
--- Number of users running scripts under the same hub.
declare LP_SESSION_COUNT: number
)";
    default:
        return {};
    }
}

std::vector<lsp::Diagnostic> getObfuscatorDiagnostics(
    ObfuscatorType type, const Luau::SourceModule& sourceModule, const TextDocument& document)
{
    std::vector<lsp::Diagnostic> diagnostics;
    if (type == ObfuscatorType::None)
        return diagnostics;

    Collector collector;
    sourceModule.root->visit(&collector);
    Rules selected = rulesFor(type);

    for (auto call : collector.calls)
    {
        auto name = globalName(call->func);
        const Rule* rule = findRule(selected, name);
        if (!rule && (type == ObfuscatorType::Luarmor || type == ObfuscatorType::LuarmorV15))
            rule = findRule(rules(luarmorRules), name);
        if (!rule && type == ObfuscatorType::LuarmorV15)
            rule = findRule(rules(luraph14Rules), name);
        if (!rule && type == ObfuscatorType::Luaprot)
            rule = findRule(rules(luaprotRules), name);
        if (!rule && type == ObfuscatorType::Moonveil)
            rule = findRule(rules(luraph14Rules), name);
        if (!rule)
        {
            if (isKnownValue(type, name))
                diagnostics.push_back(diagnostic(document, call->location, "obfuscator/value-call", std::string(name) + " is a value, not a macro"));
            continue;
        }

        if (call->args.size < rule->minArgs || call->args.size > rule->maxArgs)
            diagnostics.push_back(diagnostic(document, call->location, "obfuscator/arity", std::string(name) + " received the wrong number of arguments"));
        if ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) &&
            (name == "LPH_ENCSTR" || name == "LPH_STRENC" || name == "LPH_ENCBUF" || name == "LPH_BUFENC") && call->args.size == 2)
            diagnostics.push_back(diagnostic(document, call->location, "obfuscator/arity", std::string(name) + " accepts either one or three arguments"));
        if (call->args.size && !matches(rule->firstArgument, call->args.data[0]))
            diagnostics.push_back(diagnostic(document, call->args.data[0]->location, "obfuscator/constant-argument",
                std::string(name) + " expects " + kindName(rule->firstArgument) + " as its first argument"));
        if (!rule->statement && isExpressionStatement(collector, call))
            diagnostics.push_back(diagnostic(document, call->location, "obfuscator/expression-required",
                std::string(name) + " must be assigned, returned, passed as an argument, or immediately invoked"));

        if ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) && name == "LPH_PRECHECK" && call->args.size)
            if (auto function = call->args.data[0]->as<Luau::AstExprFunction>())
            {
                if (!hasNoArguments(function))
                    diagnostics.push_back(diagnostic(document, function->location, "obfuscator/precheck-function",
                        "LPH_PRECHECK requires an anonymous parameterless function"));
                if (functionContainsGlobal(function, "ENCRYPT"))
                    diagnostics.push_back(diagnostic(document, function->location, "obfuscator/precheck-encrypt",
                        "ENCRYPT attributes cannot be used inside LPH_PRECHECK"));
                if (functionHasUpvalues(function))
                    diagnostics.push_back(
                        diagnostic(document, function->location, "obfuscator/precheck-upvalue", "LPH_PRECHECK functions cannot capture upvalues"));
            }
        if ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) && name == "LPH_PRECHECK")
        {
            if (!isExpressionStatement(collector, call))
                diagnostics.push_back(diagnostic(document, call->location, "obfuscator/statement-required", "LPH_PRECHECK must be used as a statement"));
            if (call->args.size >= 2 && !isIntegerKey(call->args.data[1]))
                diagnostics.push_back(diagnostic(document, call->args.data[1]->location, "obfuscator/precheck-key",
                    "LPH_PRECHECK expects an integer literal or an array of integer literals"));
        }
        if (type == ObfuscatorType::Luaprot && name == "LP_INIT" && call->args.size)
        {
            if (!isExpressionStatement(collector, call))
                diagnostics.push_back(diagnostic(document, call->location, "obfuscator/statement-required", "LP_INIT must be used as a statement"));
            if (auto function = call->args.data[0]->as<Luau::AstExprFunction>(); function && functionHasUpvalues(function))
                diagnostics.push_back(diagnostic(document, function->location, "obfuscator/init-upvalue", "LP_INIT functions cannot capture upvalues"));
        }
        if ((type == ObfuscatorType::LuraphV14 || type == ObfuscatorType::Luarmor || type == ObfuscatorType::LuarmorV15 || type == ObfuscatorType::Luaprot) && name == "LPH_NO_UPVALUES" && call->args.size)
            if (auto wrapped = call->args.data[0]->as<Luau::AstExprCall>(); wrapped && findRule(rules(luraph14Rules), globalName(wrapped->func)))
                diagnostics.push_back(diagnostic(document, wrapped->location, "obfuscator/no-upvalues-nesting",
                    "LPH_NO_UPVALUES cannot directly wrap another macro"));
        if ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) &&
            (name == "LPH_ENCSTR" || name == "LPH_STRENC" || name == "LPH_ENCBUF" || name == "LPH_BUFENC") && call->args.size == 3 &&
            !isValidEncryptionKey(call->args.data[1]))
            diagnostics.push_back(diagnostic(document, call->args.data[1]->location, "obfuscator/encryption-key",
                std::string(name) + " expects a valid integer or 64-character hexadecimal key"));
        if ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) && name == "LPH_STACKALLOC")
        {
            if (!isDirectLocalInitializer(collector, call))
                diagnostics.push_back(diagnostic(document, call->location, "obfuscator/stackalloc-assignment",
                    "LPH_STACKALLOC must be assigned directly to one local variable"));
            if (auto attributes = attributesFor(collector, sourceModule, call); attributes && effectiveVmNone(collector, sourceModule, attributes))
                diagnostics.push_back(
                    diagnostic(document, call->location, "obfuscator/stackalloc-vm", "LPH_STACKALLOC cannot be used inside VM(NONE)"));
            if (call->args.size >= 2)
            {
                auto integer = call->args.data[1]->as<Luau::AstExprConstantInteger>();
                auto number = call->args.data[1]->as<Luau::AstExprConstantNumber>();
                bool valid = (integer && (integer->value == 0 || integer->value == 1)) || (number && (number->value == 0 || number->value == 1));
                if (!valid)
                    diagnostics.push_back(diagnostic(document, call->args.data[1]->location, "obfuscator/stackalloc-index",
                        "LPH_STACKALLOC's second argument must be 0 or 1"));
            }
        }
    }

    if (type == ObfuscatorType::LuraphV14 || type == ObfuscatorType::Luarmor || type == ObfuscatorType::LuarmorV15 || type == ObfuscatorType::Luaprot)
    {
        for (auto outer : collector.calls)
        {
            auto outerName = globalName(outer->func);
            auto outerRule = findRule(rules(luraph14Rules), outerName);
            if (!outerRule || !outerRule->wrapper)
                continue;
            for (auto inner : collector.calls)
            {
                if (inner == outer || !outer->location.encloses(inner->location))
                    continue;
                auto innerName = globalName(inner->func);
                auto innerRule = findRule(rules(luraph14Rules), innerName);
                if (!innerRule)
                    continue;
                if (outerName == "LPH_NO_VIRTUALIZE")
                    diagnostics.push_back(diagnostic(document, inner->location, "obfuscator/no-virtualize-nesting",
                        std::string(innerName) + " cannot be used inside LPH_NO_VIRTUALIZE"));
                else if ((outerName == "LPH_JIT" || outerName == "LPH_JIT_MAX") &&
                         (innerName == "LPH_ENCSTR" || innerName == "LPH_STRENC" || innerName == "LPH_ENCNUM" || innerName == "LPH_NUMENC"))
                    diagnostics.push_back(diagnostic(document, inner->location, "obfuscator/jit-encryption",
                        std::string(innerName) + " cannot be used inside a performance-prioritized macro"));
                else if (innerName == outerName && outerName != "LPH_JIT" && outerName != "LPH_JIT_MAX" && outer->args.size)
                    if (auto function = outer->args.data[0]->as<Luau::AstExprFunction>(); function && function->body->location.encloses(inner->location))
                    {
                        size_t boundaries = 0;
                        for (auto nestedFunction : collector.functions)
                            boundaries += nestedFunction->body->location.encloses(inner->location) && function->body->location.encloses(nestedFunction->body->location);
                        if (boundaries == 1)
                            diagnostics.push_back(diagnostic(document, inner->location, "obfuscator/direct-nesting",
                                std::string(innerName) + " cannot be directly nested inside itself"));
                    }
            }
        }
    }

    if (type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15)
        validateLuraph15Attributes(diagnostics, collector, sourceModule, document);

    if (type == ObfuscatorType::LuraphV14 || type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::Luarmor || type == ObfuscatorType::LuarmorV15 || type == ObfuscatorType::Luaprot || type == ObfuscatorType::Moonveil)
    {
        for (auto local : collector.locals)
            if (startsWith(local->name.value, "LPH"))
                diagnostics.push_back(diagnostic(document, local->location, "obfuscator/reserved-name",
                    "Identifiers beginning with LPH are reserved by Luraph"));
        for (auto global : collector.globals)
        {
            auto name = std::string_view(global->name.value);
            if (!startsWith(name, "LPH") || isKnownValue(type, name) || findRule(rules(luraph14Rules), name) ||
                ((type == ObfuscatorType::LuraphV15 || type == ObfuscatorType::LuarmorV15) && findRule(rules(luraph15Rules), name)))
                continue;
            diagnostics.push_back(diagnostic(document, global->location, "obfuscator/reserved-name",
                "Unknown identifier using Luraph's reserved LPH prefix"));
        }
    }

    return diagnostics;
}
