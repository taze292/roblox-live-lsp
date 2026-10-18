#pragma once

#include "Plugin/SourceMapping.hpp"

#include <optional>
#include <string>

struct CheckedStringSource
{
    std::string source;
    std::vector<Luau::LanguageServer::Plugin::AppliedEdit> edits;
};

std::optional<CheckedStringSource> extractCheckedStringSource(const std::string& source);
