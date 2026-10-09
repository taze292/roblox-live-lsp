#pragma once

#include "offset_discovery.hpp"

inline bool validate_offsets(const Process& process, const OffsetMap& values, const std::atomic<bool>& stopped) {
    try {
        const auto& fields = values.at("Instance");
        for (auto name : {"ClassDescriptor", "ClassName", "ChildrenStart", "ChildrenEnd", "Parent", "Name"}) {
            if (fields.at(name) > 0x1000) return false;
        }
        if (fields.count("NameContainer") && fields.at("NameContainer") > 0x1000) return false;
        auto dos = process.read<IMAGE_DOS_HEADER>(process.base);
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 1024 * 1024) return false;
        auto nt = process.read<IMAGE_NT_HEADERS64>(process.base + dos.e_lfanew);
        if (nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
        auto rvaValid = [&](const char* category) {
            return values.at(category).at("Pointer") < nt.OptionalHeader.SizeOfImage;
        };
        if (values.count("DataModel") && values.at("DataModel").count("Pointer")) {
            if (!rvaValid("DataModel")) return false;
        } else if (values.count("FakeDataModel") && values.at("FakeDataModel").count("Pointer")) {
            if (!rvaValid("FakeDataModel") || values.at("FakeDataModel").at("RealDataModel") > 0x1000) return false;
        } else if (!rvaValid("VisualEngine") || values.at("VisualEngine").at("FakeDataModel") > 0x1000 ||
            values.at("FakeDataModel").at("RealDataModel") > 0x1000) return false;
        for (auto category : {"Player", "ByteCode", "LocalScript", "ModuleScript", "Script"}) {
            if (!values.count(category)) continue;
            for (const auto& [name, value] : values.at(category)) {
                if ((name == "LocalPlayer" || name == "ModelInstance" || name == "UserId" || name == "ByteCode" ||
                     name == "Pointer" || name == "Size") && value > 0x1000) return false;
            }
        }
        if (&values != &g_offsets) g_offsets = values;
        auto dm = find_datamodel(process);
        if (!dm) return false;
        offset_discovery::Probe probe{process, stopped};
        auto container = probe.pointer(dm->addr + fields.at("ChildrenStart"));
        auto start = probe.pointer(container), end = probe.pointer(container + fields.at("ChildrenEnd"));
        if (start < 0x10000 || end <= start || (end - start) % 16 || end - start > 512 * 16) return false;
        std::unordered_set<std::string> services;
        for (auto slot = start; slot < end; slot += 16) {
            auto child = probe.pointer(slot);
            auto cls = offset_discovery::class_name(probe, child, fields.at("ClassDescriptor"), fields.at("ClassName"));
            if (cls != "Workspace" && cls != "Players" && cls != "RunService") continue;
            auto nameAddress = probe.pointer(child + (fields.count("NameContainer") ? fields.at("NameContainer") : fields.at("Name")));
            if (fields.count("NameContainer")) nameAddress += fields.at("Name");
            if (probe.string(nameAddress).empty() ||
                probe.pointer(child + fields.at("Parent")) != dm->addr) return false;
            services.insert(cls);
        }
        return services.size() == 3;
    } catch (...) { return false; }
}

inline std::filesystem::path offset_cache_path(const std::string& hash) {
    if (!valid_offset_fingerprint(hash)) return {};
    wchar_t path[32768];
    auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", path, 32768);
    if (!length || length >= 32768) return {};
    return std::filesystem::path(path) / L"RobloxLiveLsp" / L"offsets" / (hash + ".json");
}

inline void save_offset_cache(const std::string& hash) {
    auto file = offset_cache_path(hash);
    if (file.empty()) return;
    auto temporary = file;
    temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
    try {
        std::filesystem::create_directories(file.parent_path());
        auto document = offset_cache_document(hash, g_offsets);
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << document.dump();
            output.flush();
            if (!output) throw std::runtime_error("Cannot write offset cache");
        }
        if (!MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot replace offset cache");
    } catch (const std::exception& error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        std::cerr << "[External] Offset cache not saved: " << error.what() << '\n';
    }
}

inline void discover_player_offsets(const Process& process, const std::atomic<bool>& stopped) {
    auto dm = find_datamodel(process);
    if (!dm) return;
    auto players = dm->FindFirstChildOfClass("Players");
    auto workspace = dm->FindFirstChildOfClass("Workspace");
    if (!players || !workspace) return;
    offset_discovery::Probe probe{process, stopped};
    auto children = players->GetChildren();
    std::vector<std::uintptr_t> localFields;
    for (std::uintptr_t field = 8; field < 0x1000; field += 8) {
        auto pointer = probe.pointer(players->addr + field);
        if (std::any_of(children.begin(), children.end(), [&](const auto& child) { return child.addr == pointer && child.ClassName() == "Player"; }))
            localFields.push_back(field);
    }
    if (localFields.size() != 1) return;
    // shortcut: UserId stays unavailable until trustworthy player metadata can validate it.
    g_offsets["Player"]["LocalPlayer"] = localFields.front();
    RBXInstance player{probe.pointer(players->addr + localFields.front()), &process};
    auto playerName = player.Name();
    auto models = workspace->GetChildren();
    std::vector<std::uintptr_t> characterFields;
    for (std::uintptr_t field = 8; field < 0x1000; field += 8) {
        auto pointer = probe.pointer(player.addr + field);
        if (std::any_of(models.begin(), models.end(), [&](const auto& model) {
            return model.addr == pointer && model.ClassName() == "Model" && model.Name() == playerName;
        })) characterFields.push_back(field);
    }
    if (characterFields.size() == 1) g_offsets["Player"]["ModelInstance"] = characterFields.front();
}

template<class Fetch = decltype(&fetch_offsets), class Dump = decltype(&offset_discovery::discover)>
inline bool load_offsets(const Process& process, const std::string& version, const std::string& hash,
    const std::atomic<bool>& stopped, Fetch fetch = fetch_offsets, Dump dump = offset_discovery::discover) {
    if (stopped) throw std::runtime_error("Offset loading cancelled");
    try {
        bool versionSpecific = fetch(version);
        if (validate_offsets(process, g_offsets, stopped)) {
            std::cerr << "[External] Using validated remote offsets\n";
            save_offset_cache(hash);
            return versionSpecific;
        }
        std::cerr << "[External] Remote offsets do not match the attached DataModel\n";
    } catch (const std::exception& error) {
        std::cerr << "[External] Remote offsets unavailable: " << error.what() << '\n';
    }
    if (stopped) throw std::runtime_error("Offset loading cancelled");
    auto cached = read_offset_cache(offset_cache_path(hash), hash);
    if (!cached.empty() && validate_offsets(process, cached, stopped)) {
        std::cerr << "[External] Using validated executable-specific offset cache\n";
        return true;
    }
    g_offsets.clear();
    std::cerr << "[External] Discovering local offsets (last resort)\n";
    auto discovered = dump(process, stopped);
    if (!validate_offsets(process, discovered, stopped)) throw std::runtime_error("Local offsets failed live validation");
    discover_player_offsets(process, stopped);
    save_offset_cache(hash);
    std::cerr << "[External] Using locally discovered offsets\n";
    return true;
}
