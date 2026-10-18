#include "Platform/RobloxPlatform.hpp"

#include "Luau/BuiltinDefinitions.h"
#include "Luau/ConstraintSolver.h"
#include "Luau/TypeInfer.h"
#include "Luau/VisitType.h"
#include "Luau/StringUtils.h"
#include "LSP/Workspace.hpp"

LUAU_FASTFLAG(LuauCyclicRequireTypeInference)

namespace
{
struct LocalInitializerFinder final : Luau::AstVisitor
{
    Luau::AstLocal* target;
    Luau::AstExpr* value = nullptr;

    explicit LocalInitializerFinder(Luau::AstLocal* target)
        : target(target)
    {
    }

    bool visit(Luau::AstStatLocal* stat) override
    {
        for (size_t i = 0; i < stat->vars.size && i < stat->values.size; ++i)
            if (stat->vars.data[i] == target)
                value = stat->values.data[i];
        return value == nullptr;
    }
};

static Luau::AstExpr* unwrap(Luau::AstExpr* expression)
{
    while (true)
    {
        if (auto group = expression->as<Luau::AstExprGroup>())
            expression = group->expr;
        else if (auto assertion = expression->as<Luau::AstExprTypeAssertion>())
            expression = assertion->expr;
        else
            return expression;
    }
}

static std::optional<std::string> constantString(
    Luau::AstStatBlock* root, Luau::AstExpr* expression, std::unordered_set<Luau::AstLocal*>& visiting)
{
    expression = unwrap(expression);
    if (auto string = expression->as<Luau::AstExprConstantString>())
        return std::string(string->value.data, string->value.size);

    if (auto binary = expression->as<Luau::AstExprBinary>(); binary && binary->op == Luau::AstExprBinary::Concat)
    {
        auto left = constantString(root, binary->left, visiting);
        auto right = constantString(root, binary->right, visiting);
        if (left && right)
            return *left + *right;
    }

    if (auto local = expression->as<Luau::AstExprLocal>(); local && visiting.insert(local->local).second)
    {
        LocalInitializerFinder finder(local->local);
        root->visit(&finder);
        auto result = finder.value ? constantString(root, finder.value, visiting) : std::nullopt;
        visiting.erase(local->local);
        return result;
    }
    return std::nullopt;
}

static std::optional<std::string> constantString(Luau::AstStatBlock* root, Luau::AstExpr* expression)
{
    std::unordered_set<Luau::AstLocal*> visiting;
    return constantString(root, expression, visiting);
}

static bool isRequestFunction(Luau::AstExpr* expression)
{
    expression = unwrap(expression);
    if (auto global = expression->as<Luau::AstExprGlobal>())
        return global->name == "request" || global->name == "http_request" || global->name == "httprequest";
    if (auto index = expression->as<Luau::AstExprIndexName>())
        return index->index == "request";
    return false;
}

static std::string remoteTypeId(const RemoteTypeRequest& request)
{
    std::string key = request.method + "\n" + request.url + "\n" + request.body.value_or("");
    std::vector<std::pair<std::string, std::string>> headers(request.headers.begin(), request.headers.end());
    std::sort(headers.begin(), headers.end());
    for (const auto& [name, value] : headers)
        key += "\n" + name + ":" + value;

    uint64_t hash = 1469598103934665603ull;
    for (unsigned char byte : key)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return std::to_string(hash);
}

static Luau::TypeId makeDeferredRemoteType(Luau::TypeArena& arena, Luau::BuiltinTypes& builtinTypes, const std::string& id)
{
    Luau::TypeId type = arena.addType(Luau::TableType{{}, Luau::TableIndexer{builtinTypes.stringType, builtinTypes.anyType}, Luau::TypeLevel{},
        Luau::TableState::Sealed});
    Luau::getMutable<Luau::TableType>(type)->name = "any";
    Luau::attachTag(type, "RemoteType:" + id);
    return type;
}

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

static Luau::TypeId makeLoaderType(Luau::TypeArena& arena, Luau::BuiltinTypes& builtinTypes, Luau::TypePackId result)
{
    MarkRemoteFunctionsChecked visitor;
    visitor.traverse(result);
    return arena.addType(Luau::FunctionType{builtinTypes.anyTypePack, result});
}

struct MagicRemoteLoadstring final : Luau::MagicFunction
{
    RobloxPlatform* platform;
    Luau::Frontend* frontend;

    MagicRemoteLoadstring(RobloxPlatform* platform, Luau::Frontend* frontend)
        : platform(platform)
        , frontend(frontend)
    {
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope,
        const Luau::AstExprCall& call, Luau::WithPredicate<Luau::TypePackId>) override
    {
        if (call.args.size < 1)
            return std::nullopt;
        auto request = platform->parseRemoteTypeRequest(typeChecker.currentModule->root, call.args.data[0]);
        if (!request)
            return std::nullopt;

        Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
        Luau::TypePackId result;
        if (auto moduleName = platform->getRemoteTypeModule(*request))
        {
            auto module = typeChecker.resolver->getModule(*moduleName);
            result = module ? module->returnType : arena.addTypePack({typeChecker.checkRequire(scope, Luau::ModuleInfo{*moduleName}, call.location)});
        }
        else
        {
            result = arena.addTypePack({makeDeferredRemoteType(arena, *typeChecker.builtinTypes, request->id)});
            if (!platform->isRemoteTypeModule(typeChecker.currentModule->name))
                platform->requestRemoteType(*request);
        }
        return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({makeLoaderType(arena, *typeChecker.builtinTypes, result)})};
    }

    bool infer(const Luau::MagicFunctionCallContext& context) override
    {
        if (context.callSite->args.size < 1)
            return false;
        const auto& origin = FFlag::LuauCyclicRequireTypeInference ? *context.constraint->moduleName : context.solver->module->name;
        auto root = context.solver->module->root;
        if (FFlag::LuauCyclicRequireTypeInference)
        {
            // One solver may now check several cyclic modules; use this call's source, not the representative module.
            auto source = frontend ? frontend->getSourceModule(origin) : nullptr;
            if (!source)
                return false;
            root = source->root;
        }
        auto request = platform->parseRemoteTypeRequest(root, context.callSite->args.data[0]);
        if (!request)
            return false;

        Luau::TypePackId result;
        if (auto moduleName = platform->getRemoteTypeModule(*request))
        {
            auto module = context.solver->moduleResolver->getModule(*moduleName);
            if (module)
                result = module->returnType;
            else
                result = context.solver->arena->addTypePack({FFlag::LuauCyclicRequireTypeInference
                         ? context.solver->resolveModule(Luau::ModuleInfo{*moduleName}, context.callSite->location, *context.constraint->moduleName)
                         : context.solver->DEPRECATED_resolveModule(Luau::ModuleInfo{*moduleName}, context.callSite->location)});
        }
        else
        {
            result = context.solver->arena->addTypePack({makeDeferredRemoteType(*context.solver->arena, *context.solver->builtinTypes, request->id)});
            if (!platform->isRemoteTypeModule(origin))
                platform->requestRemoteType(*request);
        }
        asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(
            context.solver->arena->addTypePack({makeLoaderType(*context.solver->arena, *context.solver->builtinTypes, result)}));
        return true;
    }
};
} // namespace

std::optional<RemoteTypeRequest> RobloxPlatform::parseRemoteTypeRequest(Luau::AstStatBlock* root, Luau::AstExpr* expression)
{
    if (!remoteTypesEnabled)
        return std::nullopt;
    expression = unwrap(expression);
    RemoteTypeRequest request;

    if (auto call = expression->as<Luau::AstExprCall>())
    {
        auto index = unwrap(call->func)->as<Luau::AstExprIndexName>();
        if (index && (index->index == "HttpGet" || index->index == "HttpGetAsync" || index->index == "HttpPost" ||
                         index->index == "HttpPostAsync") &&
            call->args.size >= 1)
        {
            auto url = constantString(root, call->args.data[0]);
            if (!url)
                return std::nullopt;
            request.url = *url;
            if (index->index == "HttpPost" || index->index == "HttpPostAsync")
            {
                request.method = "POST";
                if (call->args.size >= 2)
                    request.body = constantString(root, call->args.data[1]);
            }
        }
    }

    Luau::AstExprCall* requestCall = nullptr;
    if (auto body = expression->as<Luau::AstExprIndexName>(); body && body->index == "Body")
        requestCall = unwrap(body->expr)->as<Luau::AstExprCall>();
    else if (auto body = expression->as<Luau::AstExprIndexExpr>())
    {
        auto key = constantString(root, body->index);
        if (key && *key == "Body")
            requestCall = unwrap(body->expr)->as<Luau::AstExprCall>();
    }

    if (request.url.empty() && requestCall && isRequestFunction(requestCall->func) && requestCall->args.size >= 1)
    {
        auto options = unwrap(requestCall->args.data[0])->as<Luau::AstExprTable>();
        if (!options)
            return std::nullopt;
        auto urlExpr = options->getRecord("Url");
        if (!urlExpr)
            urlExpr = options->getRecord("URL");
        auto url = urlExpr ? constantString(root, *urlExpr) : std::nullopt;
        if (!url)
            return std::nullopt;
        request.url = *url;
        if (auto method = options->getRecord("Method"))
            request.method = constantString(root, *method).value_or("GET");
        if (auto body = options->getRecord("Body"))
            request.body = constantString(root, *body);
        if (auto headers = options->getRecord("Headers"))
            if (auto table = unwrap(*headers)->as<Luau::AstExprTable>())
                for (const auto& item : table->items)
                    if (item.key)
                    {
                        auto name = constantString(root, item.key);
                        auto value = constantString(root, item.value);
                        if (name && value)
                            request.headers[*name] = *value;
                    }
    }

    if (request.url.rfind("http://", 0) != 0 && request.url.rfind("https://", 0) != 0)
        return std::nullopt;
    std::transform(request.method.begin(), request.method.end(), request.method.begin(), [](unsigned char c) { return std::toupper(c); });
    request.id = remoteTypeId(request);
    remoteTypeRequests.insert_or_assign(request.id, request);
    return request;
}

bool RobloxPlatform::hasRemoteTypeRequest(const Luau::Module& module)
{
    struct Finder final : Luau::AstVisitor
    {
        RobloxPlatform* platform;
        const Luau::Module& module;
        bool found = false;

        Finder(RobloxPlatform* platform, const Luau::Module& module)
            : platform(platform)
            , module(module)
        {
        }

        bool visit(Luau::AstExprCall* call) override
        {
            if (found)
                return false;
            auto global = unwrap(call->func)->as<Luau::AstExprGlobal>();
            found = global && global->name == "loadstring" && call->args.size >= 1 &&
                    platform->parseRemoteTypeRequest(module.root, call->args.data[0]).has_value();
            return !found;
        }
    } finder{this, module};

    module.root->visit(&finder);
    return finder.found;
}

std::optional<Luau::ModuleName> RobloxPlatform::getRemoteTypeModule(const RemoteTypeRequest& request) const
{
    if (auto module = remoteTypeModules.find(request.id); module != remoteTypeModules.end())
        return module->second;
    return std::nullopt;
}

bool RobloxPlatform::isRemoteTypeModule(const Luau::ModuleName& moduleName) const
{
    return std::any_of(remoteTypeModules.begin(), remoteTypeModules.end(), [&](const auto& entry) { return entry.second == moduleName; });
}

void RobloxPlatform::requestRemoteType(const RemoteTypeRequest& request)
{
    if (!requestedRemoteTypes.insert(request.id).second)
        return;
    workspaceFolder->client->sendNotification("$/remoteTypes/fetch", std::make_optional<json>({
                                                                          {"id", request.id},
                                                                          {"url", request.url},
                                                                          {"method", request.method},
                                                                          {"body", request.body},
                                                                          {"headers", request.headers},
                                                                      }));
}

void RobloxPlatform::activateRemoteType(const std::string& id)
{
    if (auto request = remoteTypeRequests.find(id); request != remoteTypeRequests.end())
        requestRemoteType(request->second);
}

struct SelectorMatch
{
    std::optional<std::string> className;
    std::optional<std::string> name;
    std::vector<std::pair<std::string, std::optional<std::string>>> directNamedChildren;
    std::string ancestorSelector{};
    bool directParent = false;
};

static std::optional<std::string> parseName(const std::string& compound)
{
    int depth = 0;
    for (size_t i = 0; i < compound.size(); ++i)
    {
        if (compound[i] == '(' || compound[i] == '[')
            ++depth;
        else if (compound[i] == ')' || compound[i] == ']')
            --depth;
        else if (compound[i] == '#' && depth == 0)
        {
            size_t end = i + 1;
            while (end < compound.size() && (std::isalnum(static_cast<unsigned char>(compound[end])) || compound[end] == '_' || compound[end] == '-'))
                ++end;
            if (end > i + 1)
                return compound.substr(i + 1, end - i - 1);
        }
    }
    return std::nullopt;
}

static std::optional<std::string> parseLeadingClass(const std::string& compound)
{
    size_t start = compound.find_first_not_of(" \t");
    if (start == std::string::npos || !std::isupper(static_cast<unsigned char>(compound[start])))
        return std::nullopt;

    size_t end = start;
    while (end < compound.size() && (std::isalnum(static_cast<unsigned char>(compound[end])) || compound[end] == '_'))
        ++end;
    return compound.substr(start, end - start);
}

static std::vector<SelectorMatch> parseSelectorMatches(const std::string& selector)
{
    std::vector<SelectorMatch> result;

    // Split into comma-separated groups at depth 0
    std::vector<std::string> groups;
    {
        int depth = 0;
        size_t groupStart = 0;
        for (size_t i = 0; i < selector.size(); i++)
        {
            char c = selector[i];
            if (c == '(' || c == '[')
                depth++;
            else if (c == ')' || c == ']')
                depth--;
            else if (c == ',' && depth == 0)
            {
                groups.push_back(selector.substr(groupStart, i - groupStart));
                groupStart = i + 1;
            }
        }
        groups.push_back(selector.substr(groupStart));
    }

    for (const auto& group : groups)
    {
        // Find the last combinator (> or >>) at depth 0 to isolate the last compound selector
        int depth = 0;
        size_t lastCombinatorEnd = 0; // position after the last combinator (start of last compound)
        size_t lastCombinatorStart = 0;
        bool directParent = false;

        for (size_t i = 0; i < group.size(); i++)
        {
            char c = group[i];
            if (c == '(' || c == '[')
                depth++;
            else if (c == ')' || c == ']')
                depth--;
            else if (c == '>' && depth == 0)
            {
                // Skip >> (treat as single combinator)
                size_t next = i + 1;
                if (next < group.size() && group[next] == '>')
                    next++;
                lastCombinatorEnd = next;
                lastCombinatorStart = i;
                directParent = next == i + 1;
                i = next - 1;
            }
        }

        if (depth > 0)
            continue;

        // QueryDescendants returns the last top-level compound selector.
        std::string compound = group.substr(lastCombinatorEnd);
        SelectorMatch match{parseLeadingClass(compound), parseName(compound), {}};
        if (lastCombinatorEnd)
        {
            match.ancestorSelector = group.substr(0, lastCombinatorStart);
            match.directParent = directParent;
        }

        // A direct-child :has(> Class#Name) proves the returned instance exposes .Name.
        int compoundDepth = 0;
        for (size_t i = 0; i + 5 < compound.size(); ++i)
        {
            if (compound[i] == '(' || compound[i] == '[')
                ++compoundDepth;
            else if (compound[i] == ')' || compound[i] == ']')
                --compoundDepth;
            else if (compoundDepth == 0 && compound.compare(i, 5, ":has(") == 0)
            {
                size_t close = i + 5;
                int hasDepth = 1;
                while (close < compound.size() && hasDepth > 0)
                {
                    if (compound[close] == '(')
                        ++hasDepth;
                    else if (compound[close] == ')')
                        --hasDepth;
                    ++close;
                }
                if (hasDepth != 0)
                    break;

                std::string child = compound.substr(i + 5, close - i - 6);
                size_t start = child.find_first_not_of(" \t");
                if (start != std::string::npos && child[start] == '>' && (start + 1 >= child.size() || child[start + 1] != '>') &&
                    child.find_first_of(",>()[]", start + 1) == std::string::npos)
                {
                    child.erase(0, start + 1);
                    if (auto name = parseName(child))
                        match.directNamedChildren.emplace_back(*name, parseLeadingClass(child));
                }
                i = close - 1;
            }
        }

        result.push_back(std::move(match));
    }

    return result;
}

// Parse class names from QueryDescendants CSS-like selector strings.
std::vector<std::string> parseClassNamesFromSelector(const std::string& selector)
{
    std::vector<std::string> result;
    for (auto& match : parseSelectorMatches(selector))
        if (match.className)
            result.push_back(std::move(*match.className));
    return result;
}

bool matchesSourcemapSelector(const SourceNode& node, const std::string& selector, const Luau::GlobalTypes& globals)
{
    if (selector.find_first_of("[\\\"'") != std::string::npos)
        return true;
    auto matches = parseSelectorMatches(selector);
    if (matches.empty())
        return true;
    auto isClass = [&](const std::string& actual, const std::string& expected) {
        auto actualType = globals.globalScope->lookupType(actual);
        auto expectedType = globals.globalScope->lookupType(expected);
        if (!actualType || !expectedType)
            return true;
        auto actualClass = Luau::get<Luau::ExternType>(Luau::follow(actualType->type));
        auto expectedClass = Luau::get<Luau::ExternType>(Luau::follow(expectedType->type));
        return !actualClass || !expectedClass || Luau::isSubclass(actualClass, expectedClass);
    };
    for (const auto& match : matches)
    {
        if (match.name && node.name != *match.name)
            continue;
        if (match.className && !isClass(node.className, *match.className))
            continue;
        if (!match.ancestorSelector.empty())
        {
            bool ancestorMatches = false;
            for (auto ancestor = node.parent; ancestor; ancestor = match.directParent ? nullptr : ancestor->parent)
                if (matchesSourcemapSelector(*ancestor, match.ancestorSelector, globals))
                {
                    ancestorMatches = true;
                    break;
                }
            if (!ancestorMatches)
                continue;
        }
        bool possible = true;
        for (const auto& [name, className] : match.directNamedChildren)
        {
            auto child = node.findChild(name);
            if ((!child && node.childrenComplete) || (child && className && !isClass((*child)->className, *className)))
                possible = false;
        }
        if (possible)
            return true;
    }
    return false;
}

// Magic function for `Instance:IsA("ClassName")` predicate
struct MagicInstanceIsA final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker&, const std::shared_ptr<struct Luau::Scope>&,
        const class Luau::AstExprCall&, Luau::WithPredicate<Luau::TypePackId>) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
    void refine(const Luau::MagicRefinementContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicInstanceIsA::handleOldSolver(
    Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope, const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId>)
{
    if (expr.args.size != 1)
        return std::nullopt;

    auto index = expr.func->as<Luau::AstExprIndexName>();
    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return std::nullopt;

    std::optional<Luau::LValue> lvalue = tryGetLValue(*index->expr);
    if (!lvalue)
        return std::nullopt;

    std::string className(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = typeChecker.globalScope->lookupType(className);
    if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
    {
        typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
        return std::nullopt;
    }

    auto type = Luau::follow(tfun->type);

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
    Luau::TypePackId booleanPack = arena.addTypePack({typeChecker.booleanType});
    return Luau::WithPredicate<Luau::TypePackId>{booleanPack, {Luau::IsAPredicate{std::move(*lvalue), expr.location, type}}};
}

bool MagicInstanceIsA::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size != 1)
        return false;

    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return false;

    std::string className(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = context.solver->rootScope->lookupType(className);
    if (!tfun)
    {
        if (FFlag::LuauCyclicRequireTypeInference)
            context.solver->reportError(
                Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, context.callSite->args.data[0]->location, *context.constraint->moduleName);
        else
            context.solver->DEPRECATED_reportError(
                Luau::TypeError{context.callSite->args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
    }

    return false;
}

void MagicInstanceIsA::refine(const Luau::MagicRefinementContext& context)
{
    if (context.callSite->args.size != 1 || context.discriminantTypes.empty())
        return;

    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return;

    std::optional<Luau::TypeId> discriminantTy = context.discriminantTypes[0];
    if (!discriminantTy)
        return;

    std::string className(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = context.scope->lookupType(className);
    if (!tfun)
        return;

    LUAU_ASSERT(Luau::get<Luau::BlockedType>(*discriminantTy));
    asMutable(*discriminantTy)->ty.emplace<Luau::BoundType>(Luau::follow(tfun->type));
}

// Magic function for `instance:Clone()`, so that we return the exact subclass that `instance` is, rather than just a generic Instance
struct MagicInstanceClone final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope,
        const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicInstanceClone::handleOldSolver(
    Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope, const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId>)
{
    auto index = expr.func->as<Luau::AstExprIndexName>();
    if (!index)
        return std::nullopt;

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
    auto instanceType = typeChecker.checkExpr(scope, *index->expr);
    return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({instanceType.type})};
}

bool MagicInstanceClone::infer(const Luau::MagicFunctionCallContext& context)
{
    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    if (!index)
        return false;

    // The cloned type is the self type, i.e. the first argument
    auto selfTy = Luau::first(context.arguments);
    if (!selfTy)
        return false;

    asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({*selfTy}));
    return true;
}

struct MagicInstanceFromExisting final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicInstanceFromExisting::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size < 1)
        return std::nullopt;

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
    auto instanceType = typeChecker.checkExpr(scope, *expr.args.data[0]);
    return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({instanceType.type})};
}

bool MagicInstanceFromExisting::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size < 1)
        return false;

    // The cloned type is the first argument
    auto clonedTy = Luau::first(context.arguments);
    if (!clonedTy)
        return false;

    asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({*clonedTy}));
    return true;
}

// Magic function for `Instance:FindFirstChildWhichIsA("ClassName")` and friends
struct MagicInstanceFindFirstXWhichIsA final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicInstanceFindFirstXWhichIsA::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size < 1)
        return std::nullopt;

    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return std::nullopt;

    std::string className(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = typeChecker.globalScope->lookupType(className);
    if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
    {
        typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
        return std::nullopt;
    }

    auto type = Luau::follow(tfun->type);

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
    Luau::TypeId nillableClass = Luau::makeOption(typeChecker.builtinTypes, arena, type);
    return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({nillableClass})};
}

bool MagicInstanceFindFirstXWhichIsA::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size < 1)
        return false;

    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return false;

    std::string className(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = context.solver->rootScope->lookupType(className);
    if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
    {
        if (FFlag::LuauCyclicRequireTypeInference)
            context.solver->reportError(Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, str->location, *context.constraint->moduleName);
        else
            context.solver->DEPRECATED_reportError(Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, str->location);
        return false;
    }

    auto type = Luau::follow(tfun->type);

    Luau::TypeId nillableClass = Luau::makeOption(context.solver->builtinTypes, *context.solver->arena, type);
    asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({nillableClass}));
    return true;
}

// Magic function for `EnumItem:IsA("EnumType")` predicate
struct MagicEnumItemIsA final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
    void refine(const Luau::MagicRefinementContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicEnumItemIsA::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size != 1)
        return std::nullopt;

    auto index = expr.func->as<Luau::AstExprIndexName>();
    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return std::nullopt;

    std::optional<Luau::LValue> lvalue = tryGetLValue(*index->expr);
    if (!lvalue)
        return std::nullopt;

    std::string enumItem(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = scope->lookupImportedType("Enum", enumItem);
    if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
    {
        typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownSymbol{enumItem, Luau::UnknownSymbol::Type}});
        return std::nullopt;
    }

    auto type = Luau::follow(tfun->type);

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
    Luau::TypePackId booleanPack = arena.addTypePack({typeChecker.booleanType});
    return Luau::WithPredicate<Luau::TypePackId>{booleanPack, {Luau::IsAPredicate{std::move(*lvalue), expr.location, type}}};
}

bool MagicEnumItemIsA::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size != 1)
        return false;

    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return false;

    std::string enumItem(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = context.constraint->scope->lookupImportedType("Enum", enumItem);
    if (!tfun)
    {
        if (FFlag::LuauCyclicRequireTypeInference)
            context.solver->reportError(
                Luau::UnknownSymbol{enumItem, Luau::UnknownSymbol::Type}, context.callSite->args.data[0]->location, *context.constraint->moduleName);
        else
            context.solver->DEPRECATED_reportError(
                Luau::TypeError{context.callSite->args.data[0]->location, Luau::UnknownSymbol{enumItem, Luau::UnknownSymbol::Type}});
    }

    return false;
}

void MagicEnumItemIsA::refine(const Luau::MagicRefinementContext& context)
{
    if (context.callSite->args.size != 1 || context.discriminantTypes.empty())
        return;

    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return;

    std::optional<Luau::TypeId> discriminantTy = context.discriminantTypes[0];
    if (!discriminantTy)
        return;

    std::string enumItem(str->value.data, str->value.size);
    std::optional<Luau::TypeFun> tfun = context.scope->lookupImportedType("Enum", enumItem);
    if (!tfun)
        return;

    LUAU_ASSERT(Luau::get<Luau::BlockedType>(*discriminantTy));
    asMutable(*discriminantTy)->ty.emplace<Luau::BoundType>(Luau::follow(tfun->type));
}

// Magic function for one-argument methods where the first argument expects an instance property name
// Supports type checking on the provided property
// Applies for `Instance:GetPropertyChangedSignal()`, `Instance:IsPropertyModified()`, `Instance:ResetPropertyToDefault()`
struct MagicInstancePropertyCheck final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicInstancePropertyCheck::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size != 1)
        return std::nullopt;

    auto index = expr.func->as<Luau::AstExprIndexName>();
    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return std::nullopt;


    auto instanceType = typeChecker.checkExpr(scope, *index->expr);
    auto ctv = Luau::get<Luau::ExternType>(Luau::follow(instanceType.type));
    if (!ctv)
        return std::nullopt;

    std::string property(str->value.data, str->value.size);
    if (!Luau::lookupExternTypeProp(ctv, property))
    {
        typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownProperty{instanceType.type, property}});
        return std::nullopt;
    }

    return std::nullopt;
}

bool MagicInstancePropertyCheck::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size != 1)
        return false;

    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!index || !str)
        return false;

    // The cloned type is the self type, i.e. the first argument
    auto selfTy = Luau::first(context.arguments);
    if (!selfTy)
        return false;

    auto ctv = Luau::get<Luau::ExternType>(Luau::follow(selfTy));
    if (!ctv)
        return false;

    std::string property(str->value.data, str->value.size);
    if (!Luau::lookupExternTypeProp(ctv, property))
    {
        if (FFlag::LuauCyclicRequireTypeInference)
            context.solver->reportError(
                Luau::UnknownProperty{*selfTy, property}, context.callSite->args.data[0]->location, *context.constraint->moduleName);
        else
            context.solver->DEPRECATED_reportError(Luau::TypeError{context.callSite->args.data[0]->location, Luau::UnknownProperty{*selfTy, property}});
    }

    return false;
}

// Magic function for `Instance:QueryDescendants("Selector")`, narrowing the return type based on class names in the selector
struct MagicQueryDescendants final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

template<typename Scope>
static Luau::TypeId makeSelectorType(const SelectorMatch& match, Luau::TypeId baseType, const Scope& scope, Luau::TypeArena& arena)
{
    auto base = Luau::get<Luau::ExternType>(Luau::follow(baseType));
    if (!base || (!match.name && match.directNamedChildren.empty()))
        return baseType;

    Luau::ExternType::Props props;
    if (match.name)
        props["Name"] = Luau::makeProperty(arena.addType(Luau::SingletonType{Luau::StringSingleton{*match.name}}));

    for (const auto& [name, className] : match.directNamedChildren)
    {
        auto childType = scope->lookupType(className.value_or("Instance"));
        if (childType)
            props[name] = Luau::makeProperty(Luau::follow(childType->type));
    }

    return arena.addType(Luau::ExternType{
        base->name, std::move(props), baseType, base->metatable, {}, base->userData, base->definitionModuleName, base->definitionLocation});
}

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicQueryDescendants::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size < 1)
        return std::nullopt;

    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return std::nullopt;

    std::string selectorStr(str->value.data, str->value.size);
    auto matches = parseSelectorMatches(selectorStr);
    if (matches.empty())
        return std::nullopt;

    std::vector<Luau::TypeId> classTypes;
    for (const auto& match : matches)
    {
        std::string className = match.className.value_or("Instance");
        std::optional<Luau::TypeFun> tfun = typeChecker.globalScope->lookupType(className);
        if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
        {
            typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
            return std::nullopt;
        }
        classTypes.push_back(makeSelectorType(match, Luau::follow(tfun->type), typeChecker.globalScope, *typeChecker.currentModule->internalTypes));
    }

    Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;

    Luau::TypeId elementType;
    if (classTypes.size() == 1)
    {
        elementType = classTypes[0];
    }
    else
    {
        elementType = arena.addType(Luau::UnionType{std::move(classTypes)});
    }

    Luau::TypeId arrayType = arena.addType(Luau::TableType{{}, Luau::TableIndexer{typeChecker.numberType, elementType}, Luau::TypeLevel{}, Luau::TableState::Sealed});
    return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({arrayType})};
}

bool MagicQueryDescendants::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size < 1)
        return false;

    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return false;

    std::string selectorStr(str->value.data, str->value.size);
    auto matches = parseSelectorMatches(selectorStr);
    if (matches.empty())
        return false;

    std::vector<Luau::TypeId> classTypes;
    for (const auto& match : matches)
    {
        std::string className = match.className.value_or("Instance");
        std::optional<Luau::TypeFun> tfun = context.solver->rootScope->lookupType(className);
        if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
        {
            if (FFlag::LuauCyclicRequireTypeInference)
                context.solver->reportError(Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, str->location, *context.constraint->moduleName);
            else
                context.solver->DEPRECATED_reportError(Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, str->location);
            return false;
        }
        classTypes.push_back(
            makeSelectorType(match, Luau::follow(tfun->type), context.solver->rootScope, *context.solver->arena));
    }

    Luau::TypeId elementType;
    if (classTypes.size() == 1)
    {
        elementType = classTypes[0];
    }
    else
    {
        elementType = context.solver->arena->addType(Luau::UnionType{std::move(classTypes)});
    }

    Luau::TypeId arrayType = context.solver->arena->addType(
        Luau::TableType{{}, Luau::TableIndexer{context.solver->builtinTypes->numberType, elementType}, Luau::TypeLevel{}, Luau::TableState::Sealed});
    asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({arrayType}));
    return true;
}

// Since in Roblox land, debug is extended to introduce more methods, but the api-docs
// mark the package name as `@luau` instead of `@roblox`
static void fixDebugDocumentationSymbol(Luau::TypeId ty, const std::string& libraryName)
{
    auto mutableTy = Luau::asMutable(ty);
    auto newDocumentationSymbol = mutableTy->documentationSymbol.value();
    replace(newDocumentationSymbol, "@roblox", "@luau");
    mutableTy->documentationSymbol = newDocumentationSymbol;

    if (auto* ttv = Luau::getMutable<Luau::TableType>(ty))
    {
        ttv->name = "typeof(" + libraryName + ")";
        for (auto& [name, prop] : ttv->props)
        {
            newDocumentationSymbol = prop.documentationSymbol.value();
            replace(newDocumentationSymbol, "@roblox", "@luau");
            prop.documentationSymbol = newDocumentationSymbol;
        }
    }
}

struct MagicTypeLookup final : Luau::MagicFunction
{
    std::vector<std::string> lookupList;
    std::string errorMessagePrefix;

    MagicTypeLookup(std::vector<std::string> lookupList, std::string errorMessagePrefix)
        : lookupList(std::move(lookupList))
        , errorMessagePrefix(std::move(errorMessagePrefix))
    {
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(struct Luau::TypeChecker& typeChecker,
        const std::shared_ptr<struct Luau::Scope>& scope, const class Luau::AstExprCall& expr,
        Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext&) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicTypeLookup::handleOldSolver(struct Luau::TypeChecker& typeChecker,
    const std::shared_ptr<struct Luau::Scope>&, const class Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId>)
{
    if (expr.args.size < 1)
        return std::nullopt;

    if (auto str = expr.args.data[0]->as<Luau::AstExprConstantString>())
    {
        auto className = std::string(str->value.data, str->value.size);
        if (contains(lookupList, className))
        {
            std::optional<Luau::TypeFun> tfun = typeChecker.globalScope->lookupType(className);
            if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
            {
                typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
                return std::nullopt;
            }

            auto type = Luau::follow(tfun->type);

            Luau::TypeArena& arena = *typeChecker.currentModule->internalTypes;
            Luau::TypePackId classTypePack = arena.addTypePack({type});
            return Luau::WithPredicate<Luau::TypePackId>{classTypePack};
        }
        else
        {
            typeChecker.reportError(Luau::TypeError{expr.args.data[0]->location, Luau::GenericError{errorMessagePrefix + " '" + className + "'"}});
        }
    }

    return std::nullopt;
};

bool MagicTypeLookup::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size < 1)
        return false;

    if (auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>())
    {
        auto className = std::string(str->value.data, str->value.size);
        if (contains(lookupList, className))
        {
            std::optional<Luau::TypeFun> tfun = context.solver->rootScope->lookupType(className);
            if (!tfun || !tfun->typeParams.empty() || !tfun->typePackParams.empty())
            {
                if (FFlag::LuauCyclicRequireTypeInference)
                    context.solver->reportError(Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}, context.callSite->args.data[0]->location,
                        *context.constraint->moduleName);
                else
                    context.solver->DEPRECATED_reportError(
                        Luau::TypeError{context.callSite->args.data[0]->location, Luau::UnknownSymbol{className, Luau::UnknownSymbol::Type}});
                return false;
            }

            auto type = Luau::follow(tfun->type);
            Luau::TypePackId classTypePack = context.solver->arena->addTypePack({type});
            asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(classTypePack);
            return true;
        }
        else
        {
            if (FFlag::LuauCyclicRequireTypeInference)
                context.solver->reportError(Luau::GenericError{errorMessagePrefix + " '" + className + "'"},
                    context.callSite->args.data[0]->location, *context.constraint->moduleName);
            else
                context.solver->DEPRECATED_reportError(
                    Luau::TypeError{context.callSite->args.data[0]->location, Luau::GenericError{errorMessagePrefix + " '" + className + "'"}});
        }
    }

    return false;
};

static void attachMagicFunctionSafe(Luau::TableType::Props& props, const char* property, std::shared_ptr<Luau::MagicFunction> magic)
{
    if (const auto prop = props.find(property); prop != props.end())
    {
        LUAU_ASSERT(prop->second.readTy);
        LUAU_ASSERT(Luau::is<Luau::FunctionType>(prop->second.readTy));
        Luau::attachMagicFunction(*prop->second.readTy, std::move(magic));
    }
}

static void attachTagSafe(Luau::TableType::Props& props, const char* property, const char* tagName)
{
    if (const auto prop = props.find(property); prop != props.end())
    {
        LUAU_ASSERT(prop->second.readTy);
        Luau::attachTag(*prop->second.readTy, tagName);
    }
}

struct MagicCloneFunction final : Luau::MagicFunction
{
    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& checker,
        const Luau::ScopePtr&, const Luau::AstExprCall& call, Luau::WithPredicate<Luau::TypePackId> arguments) override
    {
        auto type = Luau::first(arguments.type);
        if (call.args.size != 1 || !type || !Luau::isOverloadedFunction(Luau::follow(*type)))
            return std::nullopt;
        return Luau::WithPredicate<Luau::TypePackId>{checker.currentModule->internalTypes->addTypePack({*type})};
    }

    bool infer(const Luau::MagicFunctionCallContext& context) override
    {
        auto type = Luau::first(context.arguments);
        if (context.callSite->args.size != 1 || !type || !Luau::isOverloadedFunction(Luau::follow(*type)))
            return false;
        Luau::asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({*type}));
        return true;
    }
};

struct MagicGlobalEnvironment final : Luau::MagicFunction
{
    Luau::TypeId runtimeEnvironment;
    explicit MagicGlobalEnvironment(Luau::TypeId runtimeEnvironment = nullptr) : runtimeEnvironment(runtimeEnvironment) {}

    static Luau::TypePackId environment(Luau::TypeArena& arena, const Luau::Scope* scope, const Luau::BuiltinTypes& builtins)
    {
        Luau::TableType table{{}, Luau::TableIndexer{builtins.stringType, builtins.anyType}, Luau::TypeLevel{}, Luau::TableState::Sealed};
        for (; scope; scope = scope->parent.get())
            for (const auto& [symbol, binding] : scope->bindings)
                if (symbol.global.value)
                {
                    auto property = Luau::Property::rw(binding.typeId);
                    property.documentationSymbol = binding.documentationSymbol;
                    property.deprecated = binding.deprecated;
                    property.deprecatedSuggestion = binding.deprecatedSuggestion;
                    table.props.try_emplace(symbol.global.value, std::move(property));
                }
        return arena.addTypePack({arena.addType(std::move(table))});
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& checker,
        const Luau::ScopePtr& scope, const Luau::AstExprCall& call, Luau::WithPredicate<Luau::TypePackId>) override
    {
        if (call.args.size != 0)
            return std::nullopt;
        auto& arena = *checker.currentModule->internalTypes;
        auto result = runtimeEnvironment ? arena.addTypePack({runtimeEnvironment}) : environment(arena, scope.get(), *checker.builtinTypes);
        return Luau::WithPredicate<Luau::TypePackId>{result};
    }

    bool infer(const Luau::MagicFunctionCallContext& context) override
    {
        if (context.callSite->args.size != 0)
            return false;
        auto result = runtimeEnvironment ? context.solver->arena->addTypePack({runtimeEnvironment})
                                         : environment(*context.solver->arena, context.constraint->scope.get(), *context.solver->builtinTypes);
        Luau::asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(result);
        return true;
    }
};

static void resolveEnvironmentGlobals(Luau::AstStatBlock* root, Luau::AstNameTable& names, Luau::Allocator& allocator)
{
    struct Visitor : Luau::AstVisitor
    {
        Luau::AstNameTable& names;
        Luau::Allocator& allocator;
        Visitor(Luau::AstNameTable& names, Luau::Allocator& allocator) : names(names), allocator(allocator) {}

        Luau::AstExpr* globalAssignment(Luau::AstExpr* expression)
        {
            Luau::AstExpr* environment = nullptr;
            Luau::AstName name;
            Luau::Location location;
            if (auto index = expression->as<Luau::AstExprIndexName>())
            {
                environment = index->expr;
                name = index->index;
                location = index->indexLocation;
            }
            else if (auto index = expression->as<Luau::AstExprIndexExpr>())
            {
                auto key = index->index->as<Luau::AstExprConstantString>();
                if (!key || key->quoteStyle == Luau::AstExprConstantString::QuoteStyle::QuotedRaw ||
                    !Luau::isIdentifier(std::string_view(key->value.data, key->value.size)))
                    return expression;
                auto [identifier, token] = names.getOrAddWithType(key->value.data, key->value.size);
                if (token != Luau::Lexeme::Name)
                    return expression;
                environment = index->expr;
                name = identifier;
                location = key->location;
                ++location.begin.column;
                --location.end.column;
            }
            if (!environment)
                return expression;
            auto call = unwrap(environment)->as<Luau::AstExprCall>();
            if (!call || call->self || call->args.size != 0)
                return expression;
            auto global = unwrap(call->func)->as<Luau::AstExprGlobal>();
            if (!global || global->name != "getgenv")
                return expression;
            auto result = allocator.alloc<Luau::AstExprGlobal>(location, name);
            result->isExplicitGlobal = true;
            return result;
        }

        bool visit(Luau::AstExprCall* call) override
        {
            if (auto global = unwrap(call->func)->as<Luau::AstExprGlobal>();
                global && (global->name == "getgenv" || global->name == "getrenv"))
                global->isExplicitGlobal = true;
            return true;
        }

        bool visit(Luau::AstStatAssign* statement) override
        {
            for (size_t i = 0; i < statement->vars.size; ++i)
                statement->vars.data[i] = globalAssignment(statement->vars.data[i]);
            return true;
        }

        bool visit(Luau::AstStatCompoundAssign* statement) override
        {
            statement->var = globalAssignment(statement->var);
            return true;
        }
    } visitor{names, allocator};
    root->visit(&visitor);
}

void RobloxPlatform::mutateRegisteredDefinitions(Luau::GlobalTypes& globals, std::optional<nlohmann::json> metadata)
{
    workspaceFolder->frontend.transformAst = resolveEnvironmentGlobals;
    if (auto clone = globals.globalScope->lookup(Luau::AstName("clonefunction")); clone && Luau::is<Luau::FunctionType>(*clone))
        Luau::attachMagicFunction(*clone, std::make_shared<MagicCloneFunction>());
    if (auto runtime = globals.globalScope->lookupType("RobloxEnvironment"))
        if (auto table = Luau::get<Luau::TableType>(Luau::follow(runtime->type)))
            if (auto getrenv = globals.globalScope->lookup(Luau::AstName("getrenv")); getrenv && Luau::is<Luau::FunctionType>(*getrenv))
            {
                auto environment = *table;
                for (auto& [name, property] : environment.props)
                    if (name != "debug")
                        if (auto binding = globals.globalScope->bindings.find(Luau::AstName(name.c_str())); binding != globals.globalScope->bindings.end())
                        {
                            property = Luau::Property::rw(binding->second.typeId);
                            property.documentationSymbol = binding->second.documentationSymbol;
                        }
                auto type = globals.globalTypes.addType(std::move(environment));
                Luau::attachMagicFunction(*getrenv, std::make_shared<MagicGlobalEnvironment>(type));
            }
    if (auto getgenv = globals.globalScope->lookup(Luau::AstName("getgenv")); getgenv && Luau::is<Luau::FunctionType>(*getgenv))
        Luau::attachMagicFunction(*getgenv, std::make_shared<MagicGlobalEnvironment>());
    if (auto loadstring = globals.globalScope->lookup(Luau::AstName("loadstring")); loadstring && Luau::is<Luau::FunctionType>(*loadstring))
        Luau::attachMagicFunction(*loadstring, std::make_shared<MagicRemoteLoadstring>(this, workspaceFolder ? &workspaceFolder->frontend : nullptr));

    // HACK: Mark "debug" using `@luau` symbol instead
    if (auto it = globals.globalScope->bindings.find(Luau::AstName("debug")); it != globals.globalScope->bindings.end())
    {
        auto newDocumentationSymbol = it->second.documentationSymbol.value();
        replace(newDocumentationSymbol, "@roblox", "@luau");
        it->second.documentationSymbol = newDocumentationSymbol;
        fixDebugDocumentationSymbol(it->second.typeId, "debug");
    }

    // HACK: Mark "utf8" using `@luau` symbol instead
    if (auto it = globals.globalScope->bindings.find(Luau::AstName("utf8")); it != globals.globalScope->bindings.end())
    {
        auto newDocumentationSymbol = it->second.documentationSymbol.value();
        replace(newDocumentationSymbol, "@roblox", "@luau");
        it->second.documentationSymbol = newDocumentationSymbol;
        fixDebugDocumentationSymbol(it->second.typeId, "utf8");
    }

    // Extend Instance types
    if (auto objectType = globals.globalScope->lookupType("Object"))
    {
        if (auto* ctv = Luau::getMutable<Luau::ExternType>(objectType->type))
        {
            attachMagicFunctionSafe(ctv->props, "IsA", std::make_shared<MagicInstanceIsA>());
            attachMagicFunctionSafe(ctv->props, "GetPropertyChangedSignal", std::make_shared<MagicInstancePropertyCheck>());

            attachTagSafe(ctv->props, "IsA", "ClassNames");
            attachTagSafe(ctv->props, "GetPropertyChangedSignal", "Properties");
        }
    }

    if (auto instanceType = globals.globalScope->lookupType("Instance"))
    {
        if (auto* ctv = Luau::getMutable<Luau::ExternType>(instanceType->type))
        {
            Luau::attachTag(instanceType->type, Luau::kTypeofRootTag);

            attachMagicFunctionSafe(ctv->props, "FindFirstChildWhichIsA", std::make_shared<MagicInstanceFindFirstXWhichIsA>());
            attachMagicFunctionSafe(ctv->props, "FindFirstChildOfClass", std::make_shared<MagicInstanceFindFirstXWhichIsA>());
            attachMagicFunctionSafe(ctv->props, "FindFirstAncestorWhichIsA", std::make_shared<MagicInstanceFindFirstXWhichIsA>());
            attachMagicFunctionSafe(ctv->props, "FindFirstAncestorOfClass", std::make_shared<MagicInstanceFindFirstXWhichIsA>());
            attachMagicFunctionSafe(ctv->props, "Clone", std::make_shared<MagicInstanceClone>());
            attachMagicFunctionSafe(ctv->props, "IsPropertyModified", std::make_shared<MagicInstancePropertyCheck>());
            attachMagicFunctionSafe(ctv->props, "ResetPropertyToDefault", std::make_shared<MagicInstancePropertyCheck>());
            attachMagicFunctionSafe(ctv->props, "QueryDescendants", std::make_shared<MagicQueryDescendants>());

            // Autocomplete ClassNames for :IsA("") and counterparts
            attachTagSafe(ctv->props, "FindFirstChildWhichIsA", "ClassNames");
            attachTagSafe(ctv->props, "FindFirstChildOfClass", "ClassNames");
            attachTagSafe(ctv->props, "FindFirstAncestorWhichIsA", "ClassNames");
            attachTagSafe(ctv->props, "FindFirstAncestorOfClass", "ClassNames");

            attachTagSafe(ctv->props, "IsPropertyModified", "Properties");
            attachTagSafe(ctv->props, "ResetPropertyToDefault", "Properties");

            // Go through all the defined classes and if they are a subclass of Instance then give them the
            // same metatable identity as Instance so that equality comparison works.
            // NOTE: This will OVERWRITE any metatables set on these classes!
            // We assume that all subclasses of instance don't have any metamethods
            for (auto& [_, ty] : globals.globalScope->exportedTypeBindings)
            {
                if (auto* c = Luau::getMutable<Luau::ExternType>(ty.type))
                {
                    // Check if the ctv is a subclass of instance
                    if (Luau::isSubclass(c, ctv))
                    {
                        c->metatable = ctv->metatable;
                    }
                }
            }
        }
    }

    std::optional<RobloxDefinitionsFileMetadata> robloxMetadata = metadata;

    // Attach onto Instance.new() and Instance.fromExisting()
    if (robloxMetadata.has_value() && !robloxMetadata->CREATABLE_INSTANCES.empty())
        if (auto instanceGlobal = globals.globalScope->lookup(Luau::AstName("Instance")))
            if (auto ttv = Luau::get<Luau::TableType>(instanceGlobal.value()))
            {
                if (auto newFunction = ttv->props.find("new");
                    newFunction != ttv->props.end() && newFunction->second.readTy && Luau::get<Luau::FunctionType>(newFunction->second.readTy))
                {

                    Luau::attachTag(*newFunction->second.readTy, "CreatableInstances");
                    Luau::attachMagicFunction(
                        *newFunction->second.readTy, std::make_shared<MagicTypeLookup>(robloxMetadata->CREATABLE_INSTANCES, "Invalid class name"));
                }

                if (auto newFunction = ttv->props.find("fromExisting");
                    newFunction != ttv->props.end() && newFunction->second.readTy && Luau::get<Luau::FunctionType>(newFunction->second.readTy))
                {
                    Luau::attachMagicFunction(*newFunction->second.readTy, std::make_shared<MagicInstanceFromExisting>());
                }
            }

    // Attach onto `game:GetService()`
    if (robloxMetadata.has_value() && !robloxMetadata->SERVICES.empty())
        if (auto serviceProviderType = globals.globalScope->lookupType("ServiceProvider"))
            if (auto* ctv = Luau::getMutable<Luau::ExternType>(serviceProviderType->type);
                ctv && ctv->props.find("GetService") != ctv->props.end() && ctv->props["GetService"].readTy &&
                Luau::get<Luau::FunctionType>(ctv->props["GetService"].readTy))
            {
                Luau::attachTag(*ctv->props["GetService"].readTy, "Services");
                Luau::attachMagicFunction(
                    *ctv->props["GetService"].readTy, std::make_shared<MagicTypeLookup>(robloxMetadata->SERVICES, "Invalid service name"));
            }

    // Move Enums over as imported type bindings
    std::unordered_map<Luau::Name, Luau::TypeFun> enumTypes{};
    for (auto it = globals.globalScope->exportedTypeBindings.begin(); it != globals.globalScope->exportedTypeBindings.end();)
    {
        auto erase = false;
        auto ty = it->second.type;
        if (auto* ctv = Luau::getMutable<Luau::ExternType>(ty))
        {
            if (Luau::startsWith(ctv->name, "Enum"))
            {
                if (ctv->name == "EnumItem")
                {
                    attachMagicFunctionSafe(ctv->props, "IsA", std::make_shared<MagicEnumItemIsA>());
                    attachTagSafe(ctv->props, "IsA", "Enums");
                }
                else if (ctv->name != "Enum" && ctv->name != "Enums")
                {
                    // Erase the "Enum" at the start
                    ctv->name = ctv->name.substr(4);

                    // Move the enum over to the imported types if it is not internal, otherwise rename the type
                    if (endsWith(ctv->name, "_INTERNAL"))
                    {
                        ctv->name.erase(ctv->name.rfind("_INTERNAL"), 9);
                    }
                    else
                    {
                        enumTypes.emplace(ctv->name, it->second);
                        // Erase the metatable for the type, so it can be used in comparison
                    }

                    // Update the documentation symbol
                    Luau::asMutable(ty)->documentationSymbol = "@roblox/enum/" + ctv->name;
                    for (auto& [name, prop] : ctv->props)
                    {
                        prop.documentationSymbol = "@roblox/enum/" + ctv->name + "." + name;
                        Luau::attachTag(prop, "EnumItem");
                    }

                    // Prefix the name (after it has been placed into enumTypes) with "Enum."
                    ctv->name = "Enum." + ctv->name;

                    erase = true;
                }

                // Erase the metatable from the type to allow comparison
                ctv->metatable = std::nullopt;
            }
        }

        if (erase)
            it = globals.globalScope->exportedTypeBindings.erase(it);
        else
            ++it;
    }
    globals.globalScope->importedTypeBindings.emplace("Enum", enumTypes);
}
