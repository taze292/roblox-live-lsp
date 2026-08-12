#pragma once

#include "LSP/ClientConfiguration.hpp"
#include "LSP/TextDocument.hpp"
#include "Luau/Frontend.h"
#include "Protocol/Diagnostics.hpp"

std::string getObfuscatorDefinitions(ObfuscatorType type);
std::vector<lsp::Diagnostic> getObfuscatorDiagnostics(ObfuscatorType type, const Luau::SourceModule& sourceModule, const TextDocument& document);
