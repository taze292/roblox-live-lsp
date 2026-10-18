#include "LSP/CheckedString.hpp"
#include "LSP/TextDocument.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

static void maskFormatSpecifiers(std::string& source, size_t start, size_t end)
{
    constexpr std::string_view flags = "-+#0";
    constexpr std::string_view conversions = "cdiouxXeEfgGqs";

    for (size_t i = start; i + 1 < end; ++i)
    {
        if (source[i] != '%')
            continue;

        size_t previous = i;
        while (previous > start && std::isspace(static_cast<unsigned char>(source[previous - 1])))
            --previous;
        if (previous > start)
        {
            char before = source[previous - 1];
            if (std::isalnum(static_cast<unsigned char>(before)) || before == '_' || before == ')' || before == ']' || before == '}' ||
                before == '\'' || before == '"')
                continue;
        }

        size_t conversion = i + 1;
        while (conversion < end && flags.find(source[conversion]) != std::string_view::npos)
            ++conversion;
        while (conversion < end && std::isdigit(static_cast<unsigned char>(source[conversion])))
            ++conversion;
        if (conversion < end && source[conversion] == '.')
        {
            ++conversion;
            while (conversion < end && std::isdigit(static_cast<unsigned char>(source[conversion])))
                ++conversion;
        }
        if (conversion >= end || conversions.find(source[conversion]) == std::string_view::npos)
            continue;

        source[i] = '_';
        source[i + 1] = 'G';
        std::fill(source.begin() + i + 2, source.begin() + conversion + 1, ' ');
        i = conversion;
    }
}

std::optional<CheckedStringSource> extractCheckedStringSource(const std::string& source)
{
    std::string extracted = source;
    std::vector<Luau::LanguageServer::Plugin::TextEdit> edits;
    TextDocument document(Uri(), "luau", 0, source);
    auto positionAt = [&document](size_t offset) { return document.convertPosition(document.positionAt(offset)); };

    bool found = false;
    size_t searchFrom = 0;
    while ((searchFrom = source.find('[', searchFrom)) != std::string::npos)
    {
        size_t openerEnd = searchFrom + 1;
        while (openerEnd < source.size() && source[openerEnd] == '=')
            ++openerEnd;
        if (openerEnd >= source.size() || source[openerEnd] != '[')
        {
            ++searchFrom;
            continue;
        }

        std::string closing = "]" + source.substr(searchFrom + 1, openerEnd - searchFrom - 1) + "]";
        size_t contentStart = openerEnd + 1;
        size_t closeStart = source.find(closing, contentStart);
        if (closeStart == std::string::npos)
            break;

        size_t directive = contentStart;
        if (directive < closeStart && source[directive] == '\r')
            ++directive;
        if (directive < closeStart && source[directive] == '\n')
            ++directive;
        while (directive < closeStart && (source[directive] == ' ' || source[directive] == '\t'))
            ++directive;

        constexpr std::string_view marker = "--!check";
        if (source.compare(directive, marker.size(), marker) != 0)
        {
            searchFrom = closeStart + closing.size();
            continue;
        }

        extracted[directive + 2] = ' ';

        size_t codeStart = directive + marker.size();
        while (codeStart < closeStart && source[codeStart] != '\n')
            ++codeStart;
        if (codeStart < closeStart)
            ++codeStart;

        maskFormatSpecifiers(extracted, codeStart, closeStart);

        edits.push_back({{positionAt(searchFrom), positionAt(contentStart)}, "(((function(...)"});
        edits.push_back({{positionAt(closeStart), positionAt(closeStart + closing.size())}, "end) :: any) :: string)"});
        found = true;
        searchFrom = closeStart + closing.size();
    }

    if (!found)
        return std::nullopt;
    auto transformed = Luau::LanguageServer::Plugin::SourceMapping::fromEdits(extracted, edits);
    return CheckedStringSource{std::move(transformed.transformedSource), std::move(transformed.edits)};
}
