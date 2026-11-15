// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details

#include "Luau/AstUtils.h"
#include "Luau/Ast.h"
#include "Luau/Type.h"

namespace Luau
{

std::optional<TypeGuard> matchTypeGuard(AstExprBinary::Op op, AstExpr* left, AstExpr* right)
{
    if (op != AstExprBinary::CompareEq && op != AstExprBinary::CompareNe)
        return std::nullopt;

    // Match: x.ClassName == "SomeClass" (or "SomeClass" == x.ClassName)
    // Treat as equivalent to typeof(x) == "SomeClass"
    {
        AstExpr* propSide = left;
        AstExpr* strSide = right;
        if (right->is<AstExprIndexName>() && left->is<AstExprConstantString>())
            std::swap(propSide, strSide);

        auto* indexExpr = propSide->as<AstExprIndexName>();
        auto* strExpr = strSide->as<AstExprConstantString>();
        if (indexExpr && strExpr && indexExpr->index == "ClassName")
        {
            return TypeGuard{
                /*isTypeof*/ true,
                /*target*/ indexExpr->expr,
                /*type*/ std::string(strExpr->value.data, strExpr->value.size),
            };
        }
    }

    if (right->is<AstExprCall>())
        std::swap(left, right);

    if (!right->is<AstExprConstantString>())
        return std::nullopt;

    AstExprCall* call = left->as<AstExprCall>();
    AstExprConstantString* string = right->as<AstExprConstantString>();
    if (!call || !string)
        return std::nullopt;

    AstExprGlobal* callee = call->func->as<AstExprGlobal>();
    if (!callee)
        return std::nullopt;

    if (callee->name != "type" && callee->name != "typeof")
        return std::nullopt;

    if (call->args.size != 1)
        return std::nullopt;

    return TypeGuard{
        /*isTypeof*/ callee->name == "typeof",
        /*target*/ call->args.data[0],
        /*type*/ std::string(string->value.data, string->value.size),
    };
}

} // namespace Luau
