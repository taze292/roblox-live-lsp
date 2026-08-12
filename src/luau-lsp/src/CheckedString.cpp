#include "LSP/CheckedString.hpp"

#include <algorithm>
#include <string_view>

std::optional<CheckedStringSource> extractCheckedStringSource(const std::string& source)
{
    std::string extracted = source;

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

        size_t codeStart = directive + marker.size();
        while (codeStart < closeStart && source[codeStart] != '\n')
            ++codeStart;
        if (codeStart < closeStart)
            ++codeStart;

        size_t openerLineStart = source.rfind('\n', searchFrom);
        openerLineStart = openerLineStart == std::string::npos ? 0 : openerLineStart + 1;
        size_t openerLineEnd = source.find('\n', searchFrom);
        if (openerLineEnd == std::string::npos)
            break;

        std::fill(extracted.begin() + openerLineStart, extracted.begin() + openerLineEnd, ' ');
        extracted[openerLineStart] = '-';
        extracted[openerLineStart + 1] = '-';

        size_t closeLineStart = source.rfind('\n', closeStart);
        closeLineStart = closeLineStart == std::string::npos ? 0 : closeLineStart + 1;
        size_t closeLineEnd = source.find('\n', closeStart);
        if (closeLineEnd == std::string::npos)
            closeLineEnd = source.size();
        std::fill(extracted.begin() + closeLineStart, extracted.begin() + closeLineEnd, ' ');
        extracted[closeLineStart] = '-';
        extracted[closeLineStart + 1] = '-';
        found = true;
        searchFrom = closeStart + closing.size();
    }

    if (!found)
        return std::nullopt;
    return CheckedStringSource{std::move(extracted)};
}
