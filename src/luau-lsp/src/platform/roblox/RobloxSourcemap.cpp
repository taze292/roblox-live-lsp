#include "Luau/TypeFwd.h"
#include "Platform/RobloxPlatform.hpp"
#include "Luau/TypeInfer.h"

#include "LSP/Utils.hpp"
#include "LSP/Workspace.hpp"
#include "Luau/BuiltinDefinitions.h"
#include "Luau/ConstraintSolver.h"
#include "Luau/TimeTrace.h"
#include "LuauFileUtils.hpp"

LUAU_FASTFLAG(LuauSolverV2)

#include <cctype>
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

static std::optional<Luau::TypeId> getTypeIdForClass(const Luau::ScopePtr& globalScope, std::optional<std::string> className)
{
    std::optional<Luau::TypeFun> baseType;
    if (className.has_value())
    {
        baseType = globalScope->lookupType(className.value());
    }
    if (!baseType.has_value())
    {
        baseType = globalScope->lookupType("Instance");
    }

    if (baseType.has_value())
    {
        return baseType->type;
    }
    else
    {
        // If we reach this stage, we couldn't find the class name nor the "Instance" type
        // This most likely means a valid definitions file was not provided
        return std::nullopt;
    }
}

static Luau::TypeId getSourcemapType(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node);

struct SourcemapInstanceData final : Luau::ClassUserData
{
    const SourceNode* node;
    uint64_t generation = RobloxPlatform::g_sourcemapGeneration;

    explicit SourcemapInstanceData(const SourceNode* node) : node(node) {}
};

static const SourceNode* sourceNodeFromType(Luau::TypeId type)
{
    auto instance = Luau::get<Luau::ExternType>(Luau::follow(type));
    auto data = instance ? dynamic_cast<SourcemapInstanceData*>(instance->userData.get()) : nullptr;
    return data && data->generation == RobloxPlatform::g_sourcemapGeneration ? data->node : nullptr;
}

static void flattenInstanceTypes(Luau::TypeId type, std::vector<Luau::TypeId>& result)
{
    type = Luau::follow(type);
    if (auto variants = Luau::get<Luau::UnionType>(type))
        for (auto variant : variants->options)
            flattenInstanceTypes(variant, result);
    else if (!Luau::isNil(type) && std::find(result.begin(), result.end(), type) == result.end())
        result.push_back(type);
}

static Luau::TypeId instanceUnion(Luau::TypeArena& arena, std::vector<Luau::TypeId> types, Luau::TypeId empty)
{
    if (types.empty())
        return empty;
    if (types.size() == 1)
        return types.front();
    return arena.addType(Luau::UnionType{std::move(types)});
}

static bool hierarchyComplete(const SourceNode* node, bool recursive)
{
    if (!node->childrenComplete)
        return false;
    return !recursive || std::all_of(node->children.begin(), node->children.end(),
        [](const SourceNode* child) { return hierarchyComplete(child, true); });
}

static std::optional<Luau::TypeId> expressionType(const Luau::Scope& scope, const Luau::AstExpr* expression, Luau::TypeArena& arena)
{
    if (auto local = expression->as<Luau::AstExprLocal>())
        return scope.lookup(local->local);
    if (auto global = expression->as<Luau::AstExprGlobal>())
        return scope.lookup(global->name);
    const Luau::AstExpr* base = nullptr;
    std::string name;
    if (auto index = expression->as<Luau::AstExprIndexName>())
    {
        base = index->expr;
        name = index->index.value;
    }
    else if (auto index = expression->as<Luau::AstExprIndexExpr>())
    {
        if (auto key = index->index->as<Luau::AstExprConstantString>())
        {
            base = index->expr;
            name.assign(key->value.data, key->value.size);
        }
    }
    if (!base)
        return std::nullopt;
    auto parent = expressionType(scope, base, arena);
    if (!parent)
        return std::nullopt;
    std::vector<Luau::TypeId> variants, properties;
    flattenInstanceTypes(*parent, variants);
    for (auto variant : variants)
        if (auto instance = Luau::get<Luau::ExternType>(variant))
            if (auto property = Luau::lookupExternTypeProp(instance, name); property && property->readTy)
                properties.push_back(*property->readTy);
    if (properties.empty())
        return std::nullopt;
    return instanceUnion(arena, std::move(properties), nullptr);
}

struct MagicChildLookup final : Luau::MagicFunction
{
    const Luau::GlobalTypes& globals;
    Luau::TypeArena& arena;
    const SourceNode* node;
    bool supportsRecursiveParameter;
    bool supportsTimeoutParameter;
    bool inferCollections;
    uint64_t generation;

    MagicChildLookup(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node, bool supportsRecursiveParameter = false,
        bool supportsTimeoutParameter = false, bool inferCollections = false)
        : globals(globals)
        , arena(arena)
        , node(node)
        , supportsRecursiveParameter(supportsRecursiveParameter)
        , supportsTimeoutParameter(supportsTimeoutParameter)
        , inferCollections(inferCollections)
        , generation(RobloxPlatform::g_sourcemapGeneration)
    {
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope,
        const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
    void refine(const Luau::MagicRefinementContext& context) override;
    Luau::TypeId lookup(Luau::TypeId self, const Luau::AstExprCall& call, Luau::TypeArena& resultArena) const;
    Luau::TypeId matchingReceivers(Luau::TypeId self, const Luau::AstExprCall& call, Luau::TypeArena& resultArena) const;
};


Luau::TypeId MagicChildLookup::lookup(Luau::TypeId self, const Luau::AstExprCall& call, Luau::TypeArena& resultArena) const
{
    if (generation != RobloxPlatform::g_sourcemapGeneration || call.args.size == 0)
        return nullptr;
    std::vector<Luau::TypeId> receivers, children;
    flattenInstanceTypes(self, receivers);
    auto name = call.args.data[0]->as<Luau::AstExprConstantString>();
    bool recursive = false;
    if (supportsRecursiveParameter && call.args.size > 1)
        if (auto value = call.args.data[1]->as<Luau::AstExprConstantBool>())
            recursive = value->value;
    bool missing = false;
    std::function<void(const SourceNode*)> collect = [&](const SourceNode* parent) {
        for (auto child : parent->children)
        {
            children.push_back(getSourcemapType(globals, arena, child));
            if (recursive)
                collect(child);
        }
    };
    for (auto receiver : receivers)
    {
        auto parent = sourceNodeFromType(receiver);
        if (!parent)
            parent = node;
        if (!parent)
        {
            missing = true;
            continue;
        }
        if (name)
        {
            std::string key(name->value.data, name->value.size);
            auto child = recursive ? parent->findDescendant(key) : parent->findChild(key);
            if (child)
                children.push_back(getSourcemapType(globals, arena, *child));
            else
                missing = true;
        }
        else
            collect(parent);
    }
    if (children.empty())
    {
        if (supportsTimeoutParameter && call.args.size > 1 && !call.args.data[1]->is<Luau::AstExprConstantNil>())
            if (auto instance = getTypeIdForClass(globals.globalScope, "Instance"))
                return Luau::makeOption(globals.builtinTypes, resultArena, *instance);
        return nullptr;
    }
    if (missing || (!name && supportsRecursiveParameter))
        children.push_back(globals.builtinTypes->nilType);
    return instanceUnion(resultArena, std::move(children), globals.builtinTypes->neverType);
}

Luau::TypeId MagicChildLookup::matchingReceivers(Luau::TypeId self, const Luau::AstExprCall& call, Luau::TypeArena& resultArena) const
{
    if (!inferCollections || !supportsRecursiveParameter || generation != RobloxPlatform::g_sourcemapGeneration || call.args.size == 0)
        return nullptr;
    auto name = call.args.data[0]->as<Luau::AstExprConstantString>();
    if (!name)
        return nullptr;
    bool recursive = false;
    if (call.args.size > 1)
        if (auto value = call.args.data[1]->as<Luau::AstExprConstantBool>())
            recursive = value->value;
    std::string key(name->value.data, name->value.size);
    std::vector<Luau::TypeId> receivers, matches;
    flattenInstanceTypes(self, receivers);
    for (auto receiver : receivers)
    {
        auto parent = sourceNodeFromType(receiver);
        if (!parent)
            parent = node;
        if (!parent || !hierarchyComplete(parent, recursive) ||
            (recursive ? parent->findDescendant(key).has_value() : parent->findChild(key).has_value()))
            matches.push_back(receiver);
    }
    return instanceUnion(resultArena, std::move(matches), globals.builtinTypes->neverType);
}

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicChildLookup::handleOldSolver(
    Luau::TypeChecker& checker, const Luau::ScopePtr& scope, const Luau::AstExprCall& call, Luau::WithPredicate<Luau::TypePackId> fallback)
{
    auto index = call.func->as<Luau::AstExprIndexName>();
    if (!index || generation != RobloxPlatform::g_sourcemapGeneration)
        return std::nullopt;
    auto self = checker.checkExpr(scope, *index->expr).type;
    auto& resultArena = *checker.currentModule->internalTypes;
    auto result = lookup(self, call, resultArena);
    if (!result)
        return std::nullopt;
    fallback.type = resultArena.addTypePack({result});
    if (auto matches = matchingReceivers(self, call, resultArena))
        if (auto value = Luau::tryGetLValue(*index->expr))
            fallback.predicates.push_back(Luau::IsAPredicate{std::move(*value), call.location, matches});
    return fallback;
}

bool MagicChildLookup::infer(const Luau::MagicFunctionCallContext& context)
{
    auto self = Luau::first(context.arguments);
    if (!self)
        return false;
    auto result = lookup(*self, *context.callSite, *context.solver->arena);
    if (!result)
        return false;
    asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({result}));
    return true;
}

void MagicChildLookup::refine(const Luau::MagicRefinementContext& context)
{
    if (context.discriminantTypes.empty() || !context.discriminantTypes[0])
        return;
    auto discriminant = *context.discriminantTypes[0];
    auto index = context.callSite->func->as<Luau::AstExprIndexName>();
    if (!index || !Luau::is<Luau::BlockedType>(discriminant) || !discriminant->owningArena)
        return;
    auto& resultArena = *discriminant->owningArena;
    auto self = expressionType(*context.scope, index->expr, resultArena);
    if (self)
        if (auto matches = matchingReceivers(*self, *context.callSite, resultArena))
            asMutable(discriminant)->ty.emplace<Luau::BoundType>(matches);
}

static void attachChildLookupFunction(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node, Luau::TypeId lookupFuncTy,
    bool supportsRecursiveParameter = false, bool supportsTimeoutParameter = false, bool inferCollections = false)
{
    Luau::attachMagicFunction(
        lookupFuncTy, std::make_shared<MagicChildLookup>(globals, arena, node, supportsRecursiveParameter, supportsTimeoutParameter, inferCollections));
    Luau::attachTag(lookupFuncTy, kSourcemapGeneratedTag);
    Luau::attachTag(lookupFuncTy, "Children");
}

static void setSourcemapProperty(Luau::ExternType* ctv, Luau::TypeId ty, const std::string& name, Luau::Property property,
    OriginalSourcemapProperties* originals)
{
    if (originals)
        if (auto it = ctv->props.find(name); it != ctv->props.end() && !Luau::hasTag(it->second, kSourcemapGeneratedTag))
            (*originals)[ty].try_emplace(name, it->second);
    ctv->props.insert_or_assign(name, std::move(property));
}

struct MagicInstanceCollection final : Luau::MagicFunction
{
    const Luau::GlobalTypes& globals;
    Luau::TypeArena& arena;
    const SourceNode* node;
    std::string method;
    std::shared_ptr<Luau::MagicFunction> fallbackMagic;
    Client* client;
    uint64_t generation = RobloxPlatform::g_sourcemapGeneration;

    MagicInstanceCollection(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node, std::string method,
        std::shared_ptr<Luau::MagicFunction> fallbackMagic, Client* client)
        : globals(globals), arena(arena), node(node), method(std::move(method)), fallbackMagic(std::move(fallbackMagic)), client(client) {}

    Luau::TypeId result(Luau::TypeId self, const Luau::AstExprCall& call, Luau::TypeArena& resultArena) const
    {
        if (generation != RobloxPlatform::g_sourcemapGeneration)
            return nullptr;
        std::string selector;
        if (method == "QueryDescendants")
        {
            if (call.args.size == 0)
                return nullptr;
            auto value = call.args.data[0]->as<Luau::AstExprConstantString>();
            if (!value)
                return nullptr;
            selector.assign(value->value.data, value->value.size);
            for (const auto& className : parseClassNamesFromSelector(selector))
                if (!globals.globalScope->lookupType(className))
                    return nullptr;
        }
        bool namedQuery = method == "QueryDescendants" && selector.size() > 1 && selector.front() == '#' &&
            std::all_of(selector.begin() + 1, selector.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
        std::vector<Luau::TypeId> receivers, elements;
        flattenInstanceTypes(self, receivers);
        bool unknown = false;
        bool found = false;
        bool descendants = method == "GetDescendants" || method == "QueryDescendants";
        std::function<void(const SourceNode*)> collect = [&](const SourceNode* parent) {
            unknown = unknown || !parent->childrenComplete;
            for (auto child : parent->children)
            {
                if ((parent->className == "Players" && child->name == "LocalPlayer") ||
                    (parent->className == "Player" && child->name == "Character"))
                    continue;
                if ((method != "GetPlayers" || child->className == "Player") &&
                    (method != "QueryDescendants" || matchesSourcemapSelector(*child, selector, globals)))
                {
                    auto type = Luau::follow(getSourcemapType(globals, arena, child));
                    if (auto instance = Luau::get<Luau::ExternType>(type))
                    {
                        auto name = resultArena.addType(Luau::SingletonType{Luau::StringSingleton{child->name}});
                        auto nameProperty = Luau::Property::rw(name, globals.builtinTypes->stringType);
                        Luau::attachTag(nameProperty, kSourcemapGeneratedTag);
                        type = resultArena.addType(Luau::ExternType{instance->name,
                            {{"Name", std::move(nameProperty)}}, type, instance->metatable, instance->tags,
                            instance->userData, instance->definitionModuleName, instance->definitionLocation});
                    }
                    elements.push_back(type);
                }
                if (descendants)
                    collect(child);
            }
        };
        for (auto receiver : receivers)
        {
            auto parent = sourceNodeFromType(receiver);
            if (!parent)
                parent = node;
            if (parent)
            {
                found = true;
                collect(parent);
                if (namedQuery && client && !parent->debugId.empty() && !hierarchyComplete(parent, true))
                    client->sendNotification("$/executor/expand", std::make_optional<json>(
                        {{"debugId", parent->debugId}, {"selector", selector}, {"depth", 2}}));
            }
            else
                unknown = true;
        }
        if (!found)
            return nullptr;
        if (unknown && (!namedQuery || elements.empty()))
            elements.push_back(getTypeIdForClass(globals.globalScope, method == "GetPlayers" ? "Player" : "Instance").value());
        auto element = instanceUnion(resultArena, std::move(elements), globals.builtinTypes->neverType);
        return resultArena.addType(Luau::TableType{{}, Luau::TableIndexer{globals.builtinTypes->numberType, element},
            Luau::TypeLevel{}, Luau::TableState::Sealed});
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& checker, const Luau::ScopePtr& scope,
        const Luau::AstExprCall& call, Luau::WithPredicate<Luau::TypePackId> fallback) override
    {
        auto index = call.func->as<Luau::AstExprIndexName>();
        if (!index)
            return std::nullopt;
        auto& resultArena = *checker.currentModule->internalTypes;
        if (auto type = result(checker.checkExpr(scope, *index->expr).type, call, resultArena))
            return Luau::WithPredicate<Luau::TypePackId>{resultArena.addTypePack({type})};
        return fallbackMagic ? fallbackMagic->handleOldSolver(checker, scope, call, fallback) : std::nullopt;
    }

    bool infer(const Luau::MagicFunctionCallContext& context) override
    {
        auto self = Luau::first(context.arguments);
        if (!self)
            return false;
        auto type = result(*self, *context.callSite, *context.solver->arena);
        if (!type)
            return fallbackMagic && fallbackMagic->infer(context);
        asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({type}));
        return true;
    }
};

static void injectChildrenLookupFunctions(
    const Luau::GlobalTypes& globals, Luau::TypeArena& arena, Luau::ExternType* ctv, const Luau::TypeId& ty, const SourceNode* node,
    OriginalSourcemapProperties* originals = nullptr, bool inferCollections = false, Client* client = nullptr)
{
    if (auto instanceType = getTypeIdForClass(globals.globalScope, "Instance"))
    {
        if (inferCollections)
        {
            for (const auto& method : {"GetChildren", "GetDescendants", "QueryDescendants", "GetPlayers"})
            {
                if (std::string_view(method) == "GetPlayers" && (!node || node->className != "Players"))
                    continue;
                bool query = std::string_view(method) == "QueryDescendants";
                std::shared_ptr<Luau::MagicFunction> fallbackMagic;
                if (auto original = Luau::lookupExternTypeProp(ctv, method); original && original->readTy)
                    if (auto originalFunction = Luau::get<Luau::FunctionType>(Luau::follow(*original->readTy)))
                        fallbackMagic = originalFunction->magic;
                auto element = getTypeIdForClass(globals.globalScope, std::string_view(method) == "GetPlayers" ? "Player" : "Instance").value();
                auto array = arena.addType(Luau::TableType{{}, Luau::TableIndexer{globals.builtinTypes->numberType, element},
                    Luau::TypeLevel{}, Luau::TableState::Sealed});
                auto function = query ? Luau::makeFunction(arena, ty, {globals.builtinTypes->stringType}, {"selector"}, {array})
                                      : Luau::makeFunction(arena, ty, {}, {array});
                Luau::attachMagicFunction(function, std::make_shared<MagicInstanceCollection>(globals, arena, node, method, fallbackMagic, client));
                setSourcemapProperty(ctv, ty, method,
                    Luau::Property{function, false, {}, std::nullopt, {kSourcemapGeneratedTag}, std::nullopt}, originals);
            }
        }
        auto optionalInstanceType = Luau::makeOption(globals.builtinTypes, arena, *instanceType);
        auto findFirstChildFunction = Luau::makeFunction(arena, ty,
            {globals.builtinTypes->stringType, Luau::makeOption(globals.builtinTypes, arena, globals.builtinTypes->booleanType)},
            {"name", "recursive"}, {optionalInstanceType});

        attachChildLookupFunction(globals, arena, node, findFirstChildFunction, true, false, inferCollections);
        setSourcemapProperty(ctv, ty, "FindFirstChild", Luau::Property{
            /* type */ findFirstChildFunction,
            /* deprecated */ false,
            /* deprecatedSuggestion */ {},
            /* location */ std::nullopt,
            /* tags */ {kSourcemapGeneratedTag},
            "@roblox/globaltype/Instance.FindFirstChild",
        }, originals);

        if (FFlag::LuauSolverV2)
        {
            auto waitForChildFunction = Luau::makeFunction(
                arena, ty, {globals.builtinTypes->stringType, globals.builtinTypes->optionalNumberType}, {"name", "timeout"}, {*instanceType});
            attachChildLookupFunction(
                globals, arena, node, waitForChildFunction, /* supportsRecursiveParameter= */ false, /*supportsTimeoutParameter= */ true);
            setSourcemapProperty(ctv, ty, "WaitForChild", Luau::Property{
                /* type */ waitForChildFunction,
                /* deprecated */ false,
                /* deprecatedSuggestion */ {},
                /* location */ std::nullopt,
                /* tags */ {kSourcemapGeneratedTag},
                "@roblox/globaltype/Instance.WaitForChild",
            }, originals);
        }
        else
        {
            auto waitForChildFunction = Luau::makeFunction(arena, ty, {globals.builtinTypes->stringType}, {"name"}, {*instanceType});
            auto waitForChildWithTimeoutFunction = Luau::makeFunction(
                arena, ty, {globals.builtinTypes->stringType, globals.builtinTypes->numberType}, {"name", "timeout"}, {optionalInstanceType});
            attachChildLookupFunction(globals, arena, node, waitForChildFunction);
            attachChildLookupFunction(globals, arena, node, waitForChildWithTimeoutFunction);
            setSourcemapProperty(ctv, ty, "WaitForChild", Luau::Property{
                /* type */ Luau::makeIntersection(arena, {waitForChildFunction, waitForChildWithTimeoutFunction}),
                /* deprecated */ false,
                /* deprecatedSuggestion */ {},
                /* location */ std::nullopt,
                /* tags */ {kSourcemapGeneratedTag},
                "@roblox/globaltype/Instance.WaitForChild",
            }, originals);
        }
    }
}

struct MagicFindFirstAncestor final : Luau::MagicFunction
{
    const Luau::GlobalTypes& globals;
    Luau::TypeArena& arena;
    const SourceNode* node;

    MagicFindFirstAncestor(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node)
        : globals(globals)
        , arena(arena)
        , node(node)
    {
    }

    std::optional<Luau::WithPredicate<Luau::TypePackId>> handleOldSolver(Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope,
        const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate) override;
    bool infer(const Luau::MagicFunctionCallContext& context) override;
};

std::optional<Luau::WithPredicate<Luau::TypePackId>> MagicFindFirstAncestor::handleOldSolver(
    Luau::TypeChecker& typeChecker, const Luau::ScopePtr& scope, const Luau::AstExprCall& expr, Luau::WithPredicate<Luau::TypePackId> withPredicate)
{
    if (expr.args.size < 1)
        return std::nullopt;

    auto str = expr.args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return std::nullopt;

    // This is a O(n) search, not great!
    if (auto ancestor = node->findAncestor(std::string(str->value.data, str->value.size)))
    {
        return Luau::WithPredicate<Luau::TypePackId>{arena.addTypePack({getSourcemapType(globals, arena, *ancestor)})};
    }

    return std::nullopt;
}

bool MagicFindFirstAncestor::infer(const Luau::MagicFunctionCallContext& context)
{
    if (context.callSite->args.size < 1)
        return false;

    auto str = context.callSite->args.data[0]->as<Luau::AstExprConstantString>();
    if (!str)
        return false;

    if (auto ancestor = node->findAncestor(std::string(str->value.data, str->value.size)))
    {
        asMutable(context.result)->ty.emplace<Luau::BoundTypePack>(context.solver->arena->addTypePack({getSourcemapType(globals, arena, *ancestor)}));
        return true;
    }
    return false;
}

// Retrieves the corresponding Luau type for a Sourcemap node
// If it does not yet exist, the type is produced
static Luau::TypeId getSourcemapType(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const SourceNode* node)
{
    // Gets the type corresponding to the sourcemap node if it exists
    // Make sure to use the correct ty version (base typeChecker vs autocomplete typeChecker)
    if (node->tys.find(&globals) != node->tys.end())
        return node->tys.at(&globals);

    Luau::LazyType ltv(
        [&globals, &arena, node](Luau::LazyType& ltv) -> void
        {
            // Check if the LTV already has an unwrapped type
            if (ltv.unwrapped.load())
                return;

            // Handle if the node is no longer valid
            if (!node)
            {
                ltv.unwrapped = globals.builtinTypes->anyType;
                return;
            }

            auto instanceTy = globals.globalScope->lookupType("Instance");
            if (!instanceTy)
            {
                ltv.unwrapped = globals.builtinTypes->anyType;
                return;
            }

            // Look up the base class instance
            Luau::TypeId baseTypeId = getTypeIdForClass(globals.globalScope, node->className).value_or(nullptr);
            if (!baseTypeId)
            {
                ltv.unwrapped = globals.builtinTypes->anyType;
                return;
            }

            // Point the metatable to the metatable of "Instance" so that we allow equality
            auto* instanceCtv = Luau::get<Luau::ExternType>(instanceTy->type);
            if (!instanceCtv)
            {
                ltv.unwrapped = globals.builtinTypes->anyType;
                return;
            }
            std::optional<Luau::TypeId> instanceMetaIdentity = instanceCtv->metatable;
            // Create the ClassType representing the instance
            std::string typeName = types::getTypeName(baseTypeId).value_or(node->name);
            Luau::ExternType baseInstanceCtv{
                typeName, {}, baseTypeId, instanceMetaIdentity, {}, std::make_shared<SourcemapInstanceData>(node),
                instanceCtv->definitionModuleName, instanceCtv->definitionLocation};
            auto typeId = arena.addType(std::move(baseInstanceCtv));
            if (!node->debugId.empty())
                Luau::attachTag(typeId, kExecutorNodeTagPrefix + node->debugId);

            // Attach Parent and Children info
            // Get the mutable version of the type var
            if (auto* ctv = Luau::getMutable<Luau::ExternType>(typeId))
            {
                if (node->parent)
                {
                    if (FFlag::LuauSolverV2)
                        ctv->props["Parent"] = Luau::Property::rw(getSourcemapType(globals, arena, node->parent), instanceTy->type);
                    else
                        ctv->props["Parent"] = Luau::makeProperty(getSourcemapType(globals, arena, node->parent));
                }

                // Add children as properties
                for (const auto& child : node->children)
                    ctv->props[child->name] = Luau::Property{
                        getSourcemapType(globals, arena, child),
                        /* deprecated */ false,
                        /* deprecatedSuggestion */ {},
                        /* location */ std::nullopt,
                        /* tags */ {kSourcemapGeneratedTag},
                        /* documentationSymbol*/ std::nullopt,
                    };

                if (node->character)
                    ctv->props["Character"] = Luau::makeProperty(getSourcemapType(globals, arena, node->character));

                for (const auto& method : {"FindFirstChild", "WaitForChild", "GetChildren", "GetDescendants", "QueryDescendants"})
                    if (auto property = Luau::lookupExternTypeProp(instanceCtv, method))
                        ctv->props[method] = *property;

                if (auto instanceType = getTypeIdForClass(globals.globalScope, "Instance"))
                {
                    auto findFirstAncestorFunction = Luau::makeFunction(
                        arena, typeId, {globals.builtinTypes->stringType}, {"name"}, {Luau::makeOption(globals.builtinTypes, arena, *instanceType)});

                    Luau::attachMagicFunction(findFirstAncestorFunction, std::make_shared<MagicFindFirstAncestor>(globals, arena, node));
                    ctv->props["FindFirstAncestor"] = Luau::makeProperty(findFirstAncestorFunction, "@roblox/globaltype/Instance.FindFirstAncestor");

                }
            }

            ltv.unwrapped = typeId;
            return;
        });
    auto ty = arena.addType(std::move(ltv));
    node->tys.insert_or_assign(&globals, ty);

    return ty;
}

void addChildrenToCTV(const Luau::GlobalTypes& globals, Luau::TypeArena& arena, const Luau::TypeId& ty, const SourceNode* node,
    OriginalSourcemapProperties& originals, bool inferCollections, Client* client)
{
    if (auto* ctv = Luau::getMutable<Luau::ExternType>(ty))
    {
        // Extend the props to include the children
        for (const auto& child : node->children)
        {
            setSourcemapProperty(ctv, ty, child->name, Luau::Property{
                getSourcemapType(globals, arena, child),
                /* deprecated */ false,
                /* deprecatedSuggestion */ {},
                /* location */ std::nullopt,
                /* tags */ {kSourcemapGeneratedTag},
                /* documentationSymbol*/ std::nullopt,
            }, &originals);
        }

        // Add children lookup function
        injectChildrenLookupFunctions(globals, arena, ctv, ty, node, &originals, inferCollections, client);
    }
}

static void clearSourcemapGeneratedTypes(Luau::GlobalTypes& globals, OriginalSourcemapProperties& originals)
{
    for (const auto& [_, tfun] : globals.globalScope->exportedTypeBindings)
    {
        if (auto* ctv = Luau::getMutable<Luau::ExternType>(tfun.type))
        {
            ctv->indexer = std::nullopt;
            for (auto it = ctv->props.begin(); it != ctv->props.end();)
            {
                if (hasTag(it->second, kSourcemapGeneratedTag))
                    it = ctv->props.erase(it);
                else
                    ++it;
            }
            if (auto saved = originals.find(tfun.type); saved != originals.end())
            {
                for (auto& [name, property] : saved->second)
                    ctv->props.insert_or_assign(name, std::move(property));
                originals.erase(saved);
            }
        }
    }
}

void RobloxPlatform::clearSourcemapTypes()
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::clearSourcemapTypes", "LSP");
    g_sourcemapGeneration++;

    if (rootSourceNode)
        rootSourceNode->clearCachedTypes();
    if (liveDataModelRoot)
        liveDataModelRoot->clearCachedTypes();

    clearSourcemapGeneratedTypes(workspaceFolder->frontend.globals, originalSourcemapProperties);
    if (!FFlag::LuauSolverV2)
        clearSourcemapGeneratedTypes(workspaceFolder->frontend.globalsForAutocomplete, originalSourcemapProperties);

    for (const auto& [name, sourceNode] : workspaceFolder->frontend.sourceNodes)
    {
        workspaceFolder->frontend.markDirty(name);
        sourceNode->setInvalidModuleDependency(true, /* forAutocomplete= */ false);
        sourceNode->setInvalidModuleDependency(true, /* forAutocomplete= */ true);
    }
    
    try
    {
        workspaceFolder->frontend.clear();
    }
    catch (...) {}

    instanceTypes.clear();
}

bool RobloxPlatform::updateSourceMapFromContents(const std::string& sourceMapContents)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::updateSourceMapFromContents", "LSP");
    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Updating sourcemap from contents (" + std::to_string(sourceMapContents.size()) + " bytes)");

    updateSourceNodeMap(sourceMapContents);

    if (rootSourceNode)
    {
        workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Root node: " + rootSourceNode->name + " (" + rootSourceNode->className + "), children count: " + std::to_string(rootSourceNode->children.size()));
    }

    updateSourcemapTypes();

    workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Updating sourcemap types COMPLETED");

    return true;
}

void RobloxPlatform::updateSourcemapTypes(bool skipDiagnostics)
{
    clearSourcemapTypes();

    auto config = workspaceFolder->client->getConfiguration(workspaceFolder->rootUri);
    bool expressiveTypes = config.diagnostics.strictDatamodelTypes || FFlag::LuauSolverV2;
    instanceCollectionTypesEnabled = config.completion.inferInstanceCollections;

    // NOTE: expressive types is always enabled for autocomplete, regardless of the setting!
    // We pass the same setting even when we are registering autocomplete globals since
    // the setting impacts what happens to diagnostics (as both calls overwrite frontend.prepareModuleScope)
    workspaceFolder->client->sendTrace("Updating diagnostic types with sourcemap");
    handleSourcemapUpdate(workspaceFolder->frontend, workspaceFolder->frontend.globals, expressiveTypes);
    if (!FFlag::LuauSolverV2)
    {
        workspaceFolder->client->sendTrace("Updating autocomplete types with sourcemap");
        handleSourcemapUpdate(workspaceFolder->frontend, workspaceFolder->frontend.globalsForAutocomplete, expressiveTypes);
    }

    // External provider updates skip diagnostic recompute since they happen frequently;
    // diagnostics will refresh naturally on user edits
    if (!skipDiagnostics)
        workspaceFolder->recomputeDiagnostics(config);
}

static void mergeSourcemapNodes(json& dest, const json& src)
{
    // Merge filePaths if present
    if (src.contains("filePaths") && src["filePaths"].is_array())
    {
        if (!dest.contains("filePaths") || !dest["filePaths"].is_array())
        {
            dest["filePaths"] = src["filePaths"];
        }
        else
        {
            for (const auto& fp : src["filePaths"])
            {
                // check uniqueness
                bool exists = false;
                for (const auto& dfp : dest["filePaths"])
                {
                    if (dfp == fp)
                    {
                        exists = true;
                        break;
                    }
                }
                if (!exists)
                {
                    dest["filePaths"].push_back(fp);
                }
            }
        }
    }

    // Merge children if present
    if (src.contains("children") && src["children"].is_array())
    {
        if (!dest.contains("children") || !dest["children"].is_array())
        {
            dest["children"] = src["children"];
        }
        else
        {
            for (const auto& srcChild : src["children"])
            {
                if (!srcChild.is_object() || !srcChild.contains("name"))
                    continue;

                std::string name = srcChild["name"].get<std::string>();
                std::string className = srcChild.contains("className") ? srcChild["className"].get<std::string>() : "";

                // Find matching child in dest
                json* destChild = nullptr;
                for (auto& dc : dest["children"])
                {
                    if (dc.is_object() && dc.contains("name") && dc["name"].get<std::string>() == name)
                    {
                        std::string dcClass = dc.contains("className") ? dc["className"].get<std::string>() : "";
                        if (dcClass == className)
                        {
                            destChild = &dc;
                            break;
                        }
                    }
                }

                if (destChild)
                {
                    mergeSourcemapNodes(*destChild, srcChild);
                }
                else
                {
                    dest["children"].push_back(srcChild);
                }
            }
        }
    }
}

bool RobloxPlatform::updateSourceMap()
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::updateSourceMap", "LSP");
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

    if (sourcemapFiles.empty())
    {
        workspaceFolder->client->sendTrace("No sourcemap file specified");
        return false;
    }

    json mergedJson;
    bool hasAnyLoaded = false;

    for (const auto& file : sourcemapFiles)
    {
        std::string expanded = expandEnvironmentVariables(file);
        auto sourcemapPath = isAbsolutePath(expanded) ? Uri::file(expanded) : workspaceFolder->rootUri.resolvePath(expanded);
        workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Checking sourcemap file: " + sourcemapPath.fsPath());
        if (Luau::FileUtils::exists(sourcemapPath.fsPath()))
        {
            if (auto sourceMapContents = Luau::FileUtils::readFile(sourcemapPath.fsPath()))
            {
                workspaceFolder->client->sendLogMessage(lsp::MessageType::Info, "[RobloxSourcemap] Read " + std::to_string(sourceMapContents.value().size()) + " bytes from " + sourcemapPath.fsPath());
                try
                {
                    json j = json::parse(sourceMapContents.value());
                    if (!hasAnyLoaded)
                    {
                        mergedJson = std::move(j);
                        hasAnyLoaded = true;
                    }
                    else
                    {
                        mergeSourcemapNodes(mergedJson, j);
                    }
                }
                catch (const std::exception& e)
                {
                    workspaceFolder->client->sendLogMessage(lsp::MessageType::Error, "[RobloxSourcemap] JSON parse error in " + file + ": " + e.what());
                }
            }
            else
            {
                workspaceFolder->client->sendLogMessage(lsp::MessageType::Error, "[RobloxSourcemap] Failed to read contents of: " + sourcemapPath.fsPath());
            }
        }
        else
        {
            workspaceFolder->client->sendLogMessage(lsp::MessageType::Warning, "[RobloxSourcemap] File does not exist: " + sourcemapPath.fsPath());
        }
    }

    if (hasAnyLoaded)
    {
        workspaceFolder->client->sendTrace("Updating merged sourcemap contents...");
        return updateSourceMapFromContents(mergedJson.dump());
    }
    else if (pluginInfo)
    {
        workspaceFolder->client->sendTrace("Creating sourcemap from plugin provided information");
        workspaceFolder->client->sendLogMessage(
            lsp::MessageType::Info, "Couldn't find " + sourcemapFileName + " for workspace '" + workspaceFolder->name +
                                        "'. Using available datamodel info from companion plugin (require paths may be missing)");
        return updateSourceMapFromContents("{\"name\":\"Default\",\"className\":\"DataModel\",\"children\":[]}");
    }
    else
    {
        workspaceFolder->client->sendTrace("No sourcemap file or plugin information found, cannot update sourcemap");
        return false;
    }
}

// Rojo's `emitLegacyScripts: false` maps `*.client.luau` to a `Script` with
// `RunContext = Client` (and `*.server.luau` to `RunContext = Server`). The sourcemap
// cannot express RunContext, so the class name alone would misclassify these as server
// scripts (#1594). For scripts emitted by Rojo's default sync rules, the file suffix
// reflects the run context, so it takes precedence over the bare `Script` class.
static std::optional<ScriptContext> scriptContextFromFilePathSuffix(const SourceNode* node)
{
    if (auto filePath = node->getScriptFilePath())
    {
        if (endsWith(*filePath, ".client.lua") || endsWith(*filePath, ".client.luau"))
            return ScriptContext::Client;
        if (endsWith(*filePath, ".server.lua") || endsWith(*filePath, ".server.luau"))
            return ScriptContext::Server;
    }
    return std::nullopt;
}

void RobloxPlatform::writePathsToMap(SourceNode* node, const std::string& base, ScriptContext parentNameContext)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::writePathsToMap", "LSP");
    node->virtualPath = base;
    virtualPathsToSourceNodes[base] = node;
    if (!node->debugId.empty())
        executorNodesByDebugId[node->debugId] = node;

    if (auto realPath = getRealPathFromSourceNode(node))
    {
        realPathsToSourceNodes.insert_or_assign(*realPath, node);
    }

    if (node->className == "LocalScript")
        node->scriptContext = ScriptContext::Client; // client by class invariant, never overridden
    else if (node->className == "Script")
        node->scriptContext = scriptContextFromFilePathSuffix(node).value_or(ScriptContext::Server);
    else
        node->scriptContext = parentNameContext;

    ScriptContext childNameContext;
    if (node->name == "ServerScriptService" || node->name == "ServerStorage")
        childNameContext = ScriptContext::Server;
    else if (node->name == "StarterPlayer" || node->name == "StarterGui" || node->name == "StarterPack" || node->name == "ReplicatedFirst")
        childNameContext = ScriptContext::Client;
    else
        childNameContext = parentNameContext;

    for (auto& child : node->children)
    {
        child->parent = node;
        writePathsToMap(child, base + "/" + child->name, childNameContext);
    }
}

static size_t countSourceNodes(const SourceNode* node)
{
    size_t count = 1;
    for (const auto* child : node->children)
        count += countSourceNodes(child);
    return count;
}

void RobloxPlatform::rebuildPathMaps()
{
    realPathsToSourceNodes.clear();
    virtualPathsToSourceNodes.clear();
    executorNodesByDebugId.clear();
    if (rootSourceNode)
    {
        const size_t nodeCount = countSourceNodes(rootSourceNode);
        virtualPathsToSourceNodes.reserve(nodeCount);
        executorNodesByDebugId.reserve(nodeCount);
        writePathsToMap(rootSourceNode, rootSourceNode->className == "DataModel" ? "game" : "ProjectRoot");
    }
    if (liveDataModelRoot)
        writePathsToMap(liveDataModelRoot, "game");
}

void RobloxPlatform::clearLiveDataModel()
{
    if (liveDataModelRoot)
        liveDataModelRoot->clearCachedTypes();
    liveDataModelRoot = nullptr;
    liveDataModelAllocator.clear();
}

SourceNode* RobloxPlatform::getDataModelSourceRoot() const
{
    if (rootSourceNode && rootSourceNode->className == "DataModel")
        return rootSourceNode;
    return liveDataModelRoot;
}

void RobloxPlatform::eraseExecutorSubtree(SourceNode* node)
{
    for (auto* child : node->children)
        eraseExecutorSubtree(child);
    if (!node->debugId.empty())
        executorNodesByDebugId.erase(node->debugId);
    virtualPathsToSourceNodes.erase(node->virtualPath);
    if (auto realPath = getRealPathFromSourceNode(node))
        realPathsToSourceNodes.erase(*realPath);
    for (const auto& path : node->filePaths)
    {
        if (!Luau::startsWith(path, "luau-internal-source://bytecode/executor/"))
            continue;
        generatedModuleSources.erase(path);
        generatedModuleBytecodes.erase(path);
        decompiledModuleSources.erase(path);
        requestedModuleSources.erase(path);
    }
    node->tys.clear();
    if (pluginSourceNodeAllocator.contains(node))
        reusablePluginSourceNodes.push_back(node);
}

SourceNode* RobloxPlatform::createExecutorSubtree(const json& data, SourceNode* parent)
{
    if (!data.is_object() || !data.contains("name") || !data["name"].is_string() || !data.contains("className") ||
        !data["className"].is_string())
        return nullptr;

    const std::string debugId = data.value("debugId", "");
    if (!debugId.empty())
    {
        if (auto existing = executorNodesByDebugId.find(debugId); existing != executorNodesByDebugId.end())
            return existing->second;
    }

    SourceNode* node;
    SourceNode value(data["name"].get<std::string>(), data["className"].get<std::string>(), {}, {}, true, debugId,
        data.value("childrenComplete", true));
    if (reusablePluginSourceNodes.empty())
        node = pluginSourceNodeAllocator.allocate(std::move(value));
    else
    {
        node = reusablePluginSourceNodes.back();
        reusablePluginSourceNodes.pop_back();
        *node = std::move(value);
    }
    node->parent = parent;
    node->characterDebugId = data.value("characterDebugId", "");
    parent->children.push_back(node);

    ScriptContext context = parent->scriptContext;
    if (parent->name == "ServerScriptService" || parent->name == "ServerStorage")
        context = ScriptContext::Server;
    else if (parent->name == "StarterPlayer" || parent->name == "StarterGui" || parent->name == "StarterPack" ||
             parent->name == "ReplicatedFirst")
        context = ScriptContext::Client;
    writePathsToMap(node, parent->virtualPath + "/" + node->name, context);

    if (data.contains("children") && data["children"].is_array())
        for (const auto& child : data["children"])
            createExecutorSubtree(child, node);
    return node;
}

void RobloxPlatform::updateSourceNodeMap(const std::string& sourceMapContents)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::updateSourceNodeMap", "LSP");
    g_sourcemapGeneration++;
    rootSourceNode = nullptr;
    sourceNodeAllocator.clear();
    reusablePluginSourceNodes.clear();
    pluginSourceNodeAllocator.clear();
    realPathsToSourceNodes.clear();
    virtualPathsToSourceNodes.clear();

    try
    {
        auto j = json::parse(sourceMapContents);
        rootSourceNode = SourceNode::fromJson(j, sourceNodeAllocator);
    }
    catch (const std::exception& e)
    {
        // TODO: log message? NOTE: this function can be called from CLI
        if (workspaceFolder && workspaceFolder->client) {
            workspaceFolder->client->sendLogMessage(lsp::MessageType::Error, "Sourcemap parsing failed, sourcemap is not loaded: " + std::string(e.what()));
        }
        std::cerr << "Sourcemap parsing failed, sourcemap is not loaded: " << e.what() << '\n';
        rootSourceNode = nullptr;
        sourceNodeAllocator.clear();
        return;
    }

    // Mutate with plugin info
    hydrateSourcemapWithPluginInfo();

    // Write paths
    rebuildPathMaps();
}

void RobloxPlatform::updateSourceNodeMap(SourceNode* newRoot, Luau::TypedAllocator<SourceNode>&& newAlloc)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::updateSourceNodeMapFromTree", "LSP");
    g_sourcemapGeneration++;
    rootSourceNode = newRoot;
    sourceNodeAllocator.clear(); // TypedAllocator move assignment defaults and leaks LHS without this
    sourceNodeAllocator = std::move(newAlloc);
    reusablePluginSourceNodes.clear();
    pluginSourceNodeAllocator.clear();
    realPathsToSourceNodes.clear();
    virtualPathsToSourceNodes.clear();

    if (!rootSourceNode)
        return;

    // Mutate with plugin info
    hydrateSourcemapWithPluginInfo();

    // Write paths
    rebuildPathMaps();
}

// TODO: expressiveTypes is used because of a Luau issue where we can't cast a most specific Instance type (which we create here)
// to another type. For the time being, we therefore make all our DataModel instance types marked as "any".
// Remove this once Luau has improved
void RobloxPlatform::handleSourcemapUpdate(Luau::Frontend& frontend, const Luau::GlobalTypes& globals, bool expressiveTypes)
{
    LUAU_TIMETRACE_SCOPE("RobloxPlatform::handleSourcemapUpdate", "LSP");
    if (!rootSourceNode)
        return;

    for (const auto& [debugId, node] : executorNodesByDebugId)
    {
        auto character = executorNodesByDebugId.find(node->characterDebugId);
        node->character = character != executorNodesByDebugId.end() && character->second->className == "Model" ? character->second : nullptr;
    }

    if (auto instance = getTypeIdForClass(globals.globalScope, "Instance"))
        if (auto ctv = Luau::getMutable<Luau::ExternType>(*instance))
            injectChildrenLookupFunctions(globals, instanceTypes, ctv, *instance, nullptr, &originalSourcemapProperties,
                instanceCollectionTypesEnabled, workspaceFolder->client);

    // Create types for the project root and, when they differ, the live DataModel root.
    getSourcemapType(globals, instanceTypes, rootSourceNode);
    SourceNode* dataModelRoot = getDataModelSourceRoot();
    if (dataModelRoot && dataModelRoot != rootSourceNode)
        getSourcemapType(globals, instanceTypes, dataModelRoot);

    // Modify sourcemap types
    if (dataModelRoot)
    {
        // Mutate DataModel with its children
        if (auto dataModelType = globals.globalScope->lookupType("DataModel"))
            addChildrenToCTV(globals, instanceTypes, dataModelType->type, dataModelRoot, originalSourcemapProperties,
                instanceCollectionTypesEnabled, workspaceFolder->client);

        // Mutate globally-registered Services to include children information (so it's available through :GetService)
        for (const auto& service : dataModelRoot->children)
        {
            auto serviceName = service->className; // We know it must be a service of the same class name
            if (auto serviceType = globals.globalScope->lookupType(serviceName))
                addChildrenToCTV(globals, instanceTypes, serviceType->type, service, originalSourcemapProperties,
                    instanceCollectionTypesEnabled, workspaceFolder->client);
        }

        // Add containers to player and copy over instances
        // TODO: Player.Character should contain StarterCharacter instances
        if (auto playerType = globals.globalScope->lookupType("Player"))
        {
            if (auto* ctv = Luau::getMutable<Luau::ExternType>(playerType->type))
            {
                // Player.Backpack should be defined
                if (auto backpackType = globals.globalScope->lookupType("Backpack"))
                {
                    ctv->props["Backpack"] = Luau::makeProperty(backpackType->type);
                    // TODO: should we duplicate StarterPack into here as well? Is that a reasonable assumption to make?
                }

                // Player.PlayerGui should contain StarterGui instances
                if (auto playerGuiType = globals.globalScope->lookupType("PlayerGui"))
                {
                    ctv->props["PlayerGui"] = Luau::makeProperty(playerGuiType->type);
                }

                // Player.StarterGear should contain StarterPack instances
                if (auto starterGearType = globals.globalScope->lookupType("StarterGear"))
                {
                    ctv->props["StarterGear"] = Luau::makeProperty(starterGearType->type);
                }

                // Player.PlayerScripts should contain StarterPlayerScripts instances
                if (auto playerScriptsType = globals.globalScope->lookupType("PlayerScripts"))
                {
                    ctv->props["PlayerScripts"] = Luau::makeProperty(playerScriptsType->type);
                }
            }
        }
    }

    // Prepare module scope so that we can dynamically reassign the type of "script" to retrieve instance info
    frontend.prepareModuleScope = [this, &frontend, expressiveTypes](const Luau::ModuleName& name, const Luau::ScopePtr& scope, bool forAutocomplete)
    {
        Luau::GlobalTypes& globals = (forAutocomplete && !FFlag::LuauSolverV2) ? frontend.globalsForAutocomplete : frontend.globals;

        // TODO: we hope to remove these in future!
        if (!expressiveTypes && !forAutocomplete && !FFlag::LuauSolverV2)
        {
            scope->bindings[Luau::AstName("script")] = Luau::Binding{globals.builtinTypes->anyType};
            scope->bindings[Luau::AstName("workspace")] = Luau::Binding{globals.builtinTypes->anyType};
            scope->bindings[Luau::AstName("game")] = Luau::Binding{globals.builtinTypes->anyType};
        }

        if (expressiveTypes || forAutocomplete)
            if (auto node = isVirtualPath(name) ? getSourceNodeFromVirtualPath(name) : getSourceNodeFromRealPath(fileResolver->getUri(name)))
                scope->bindings[Luau::AstName("script")] = Luau::Binding{getSourcemapType(globals, instanceTypes, node.value())};
    };
}

std::optional<const SourceNode*> RobloxPlatform::getSourceNodeFromVirtualPath(const Luau::ModuleName& name) const
{
    if (auto it = virtualPathsToSourceNodes.find(name); it != virtualPathsToSourceNodes.end())
        return it->second;
    return std::nullopt;
}

std::optional<const SourceNode*> RobloxPlatform::getSourceNodeFromRealPath(const Uri& name) const
{
    if (auto it = realPathsToSourceNodes.find(name); it != realPathsToSourceNodes.end())
        return it->second;
    return std::nullopt;
}

Luau::ModuleName RobloxPlatform::getVirtualPathFromSourceNode(const SourceNode* sourceNode)
{
    return sourceNode->virtualPath;
}

std::optional<Uri> RobloxPlatform::getRealPathFromSourceNode(const SourceNode* sourceNode) const
{
    // NOTE: this filepath is generated by the sourcemap, which is relative to the cwd where the sourcemap
    // command was run from. Hence, we concatenate it to the end of the workspace path, and normalise the result
    // TODO: make sure this is correct once we make sourcemap.json generic
    if (auto filePath = sourceNode->getScriptFilePath())
        return (Luau::startsWith(*filePath, "internal://") || Luau::startsWith(*filePath, "luau-internal-source://")) ? Uri::parse(*filePath) : fileResolver->rootUri.resolvePath(*filePath);

    return std::nullopt;
}
