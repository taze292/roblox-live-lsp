#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <nlohmann/json.hpp>

using OffsetMap = std::unordered_map<std::string, std::unordered_map<std::string, std::uintptr_t>>;

inline OffsetMap parse_offsets(const nlohmann::json& document) {
    const auto& entries = document.contains("Offsets") ? document.at("Offsets") : document;
    if (!entries.is_object()) throw std::runtime_error("Invalid offset object");
    OffsetMap result;
    for (const auto& [category, fields] : entries.items()) {
        if (!fields.is_object()) continue;
        for (const auto& [field, value] : fields.items()) {
            if (!value.is_number_integer()) continue;
            if ((!value.is_number_unsigned() && value.get<std::int64_t>() < 0) || value.get<std::uint64_t>() > UINT32_MAX)
                throw std::runtime_error("Offset outside supported range: " + category + "." + field);
            result[category][field] = value.get<std::uintptr_t>();
        }
    }
    if (result.empty()) throw std::runtime_error("Empty offset object");
    return result;
}

inline bool valid_offset_fingerprint(const std::string& hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}

inline OffsetMap read_offset_cache(const std::filesystem::path& file, const std::string& hash) {
    if (!valid_offset_fingerprint(hash)) return {};
    try {
        if (std::filesystem::file_size(file) > 1024 * 1024) return {};
        std::ifstream stream(file, std::ios::binary);
        nlohmann::json document;
        stream >> document;
        if (document.at("schema") != 1 || document.at("sha256") != hash || document.at("architecture") != "x64") return {};
        return parse_offsets(document.at("offsets"));
    } catch (...) {
        return {};
    }
}

inline nlohmann::json offset_cache_document(const std::string& hash, const OffsetMap& offsets) {
    if (!valid_offset_fingerprint(hash)) throw std::runtime_error("Invalid executable fingerprint");
    parse_offsets(nlohmann::json(offsets));
    return {{"schema", 1}, {"sha256", hash}, {"architecture", "x64"}, {"offsets", offsets}};
}
