#pragma once

#include "Luau/Location.h"

#include <optional>
#include <string>

struct CheckedStringSource
{
    std::string source;
};

std::optional<CheckedStringSource> extractCheckedStringSource(const std::string& source);
