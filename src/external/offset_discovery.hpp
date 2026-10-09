#pragma once

#include "instance.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <unordered_set>

namespace offset_discovery {

struct Probe {
    const Process& process;
    const std::atomic<bool>& stopped;
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);

    void check() const {
        if (stopped || std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("Local offset discovery cancelled or timed out");
    }
    std::vector<std::uint8_t> bytes(std::uintptr_t address, std::size_t size) const {
        check();
        try { return process.read_bytes(address, size); } catch (...) { return {}; }
    }
    std::uintptr_t pointer(std::uintptr_t address) const {
        auto data = bytes(address, 8);
        std::uintptr_t value = 0;
        if (data.size() == 8) std::memcpy(&value, data.data(), 8);
        return value;
    }
    std::string string(std::uintptr_t address) const {
        auto header = bytes(address, 32);
        if (header.size() != 32) return {};
        std::uint64_t length = 0, capacity = 0;
        std::memcpy(&length, header.data() + 16, 8);
        std::memcpy(&capacity, header.data() + 24, 8);
        if (!length || length > 128 || capacity < length) return {};
        auto data = capacity < 16 ? bytes(address, length) : bytes(pointer(address), length);
        if (data.size() != length) return {};
        return {reinterpret_cast<const char*>(data.data()), data.size()};
    }
};

struct Section {
    std::uint32_t rva;
    bool writable;
    std::vector<std::uint8_t> data;
};

inline std::vector<Section> sections(const Probe& probe) {
    auto dos = probe.process.read<IMAGE_DOS_HEADER>(probe.process.base);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 1024 * 1024)
        throw std::runtime_error("Invalid PE header");
    auto ntAddress = probe.process.base + dos.e_lfanew;
    auto nt = probe.process.read<IMAGE_NT_HEADERS64>(ntAddress);
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.FileHeader.NumberOfSections > 96 ||
        nt.OptionalHeader.SizeOfImage > 1024 * 1024 * 1024)
        throw std::runtime_error("Unsupported PE image");
    std::vector<Section> result;
    std::size_t total = 0;
    auto headers = ntAddress + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
    for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        probe.check();
        auto section = probe.process.read<IMAGE_SECTION_HEADER>(headers + i * sizeof(IMAGE_SECTION_HEADER));
        auto size = section.Misc.VirtualSize;
        if (!(section.Characteristics & IMAGE_SCN_MEM_READ) || (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) || !size) continue;
        if (section.VirtualAddress > nt.OptionalHeader.SizeOfImage || size > nt.OptionalHeader.SizeOfImage - section.VirtualAddress ||
            size > 128 * 1024 * 1024 || total + size > 256 * 1024 * 1024)
            throw std::runtime_error("PE section exceeds discovery budget");
        total += size;
        Section snapshot{section.VirtualAddress, (section.Characteristics & IMAGE_SCN_MEM_WRITE) != 0, std::vector<std::uint8_t>(size)};
        for (std::size_t pos = 0; pos < size; pos += 64 * 1024) {
            auto block = probe.bytes(probe.process.base + section.VirtualAddress + pos, std::min<std::size_t>(64 * 1024, size - pos));
            std::copy(block.begin(), block.end(), snapshot.data.begin() + pos);
        }
        result.push_back(std::move(snapshot));
    }
    return result;
}

inline std::vector<std::uintptr_t> datamodel_vtables(const Probe& probe, const std::vector<Section>& image) {
    const std::string typeName = ".?AVDataModel@RBX@@";
    std::unordered_set<std::uint32_t> types, locators;
    for (const auto& section : image) {
        for (auto it = section.data.begin(); it != section.data.end();) {
            probe.check();
            it = std::search(it, section.data.end(), typeName.begin(), typeName.end());
            if (it == section.data.end()) break;
            auto position = static_cast<std::size_t>(it - section.data.begin());
            if (position >= 16 && position + typeName.size() < section.data.size() && it[typeName.size()] == 0)
                types.insert(section.rva + static_cast<std::uint32_t>(position) - 16);
            ++it;
        }
    }
    for (const auto& section : image) {
        for (std::size_t pos = 0; pos + 24 <= section.data.size(); pos += 4) {
            if (!(pos % 65536)) probe.check();
            std::uint32_t fields[6];
            std::memcpy(fields, section.data.data() + pos, sizeof(fields));
            if (fields[0] == 1 && fields[1] <= 0x1000 && fields[2] == 0 && types.count(fields[3]) && fields[5] == section.rva + pos)
                locators.insert(fields[5]);
        }
    }
    std::vector<std::uintptr_t> tables;
    for (const auto& section : image) {
        for (std::size_t pos = 0; pos + 16 <= section.data.size(); pos += 8) {
            if (!(pos % 65536)) probe.check();
            std::uintptr_t address;
            std::memcpy(&address, section.data.data() + pos, 8);
            if (address >= probe.process.base && address - probe.process.base <= UINT32_MAX &&
                locators.count(static_cast<std::uint32_t>(address - probe.process.base)))
                tables.push_back(probe.process.base + section.rva + pos + 8);
        }
    }
    return tables;
}

inline std::string class_name(const Probe& probe, std::uintptr_t object, std::uintptr_t descriptor, std::uintptr_t name) {
    return probe.string(probe.pointer(probe.pointer(object + descriptor) + name));
}

inline std::optional<OffsetMap> instance_layout(const Probe& probe, std::uintptr_t dm) {
    auto object = probe.bytes(dm, 0x200);
    if (object.size() != 0x200) return std::nullopt;
    std::vector<OffsetMap> matches;
    for (std::uintptr_t descriptor = 8; descriptor < 0x200; descriptor += 8) {
        std::uintptr_t desc;
        std::memcpy(&desc, object.data() + descriptor, 8);
        if (desc < 0x10000) continue;
        auto metadata = probe.bytes(desc, 0x40);
        if (metadata.size() != 0x40) continue;
        for (std::uintptr_t className = 0; className < 0x40; className += 8) {
            std::uintptr_t name;
            std::memcpy(&name, metadata.data() + className, 8);
            if (probe.string(name) != "DataModel") continue;
            for (std::uintptr_t children = 8; children < 0x200; children += 8) {
                auto container = probe.pointer(dm + children);
                auto start = probe.pointer(container);
                auto end = probe.pointer(container + 8);
                if (start < 0x10000 || end <= start || (end - start) % 16 || end - start > 512 * 16) continue;
                std::vector<std::pair<std::uintptr_t, std::string>> services;
                for (auto slot = start; slot < end; slot += 16) {
                    auto child = probe.pointer(slot);
                    auto cls = class_name(probe, child, descriptor, className);
                    if (cls == "Workspace" || cls == "Players" || cls == "RunService") services.emplace_back(child, cls);
                }
                if (services.size() != 3) continue;
                std::vector<std::uintptr_t> parents;
                for (std::uintptr_t parent = 8; parent < 0x200; parent += 8) {
                    if (std::all_of(services.begin(), services.end(), [&](const auto& service) { return probe.pointer(service.first + parent) == dm; }))
                        parents.push_back(parent);
                }
                if (parents.size() != 1) continue;
                for (std::uintptr_t nameField = 8; nameField < 0x200; nameField += 8) {
                    for (int nested = -1; nested < 0x40; nested += nested < 0 ? 1 : 8) {
                        bool valid = std::all_of(services.begin(), services.end(), [&](const auto& service) {
                            auto pointer = probe.pointer(service.first + nameField);
                            auto text = probe.string(nested < 0 ? pointer : pointer + nested);
                            return !text.empty() && text.find('\0') == std::string::npos;
                        });
                        if (!valid) continue;
                        OffsetMap layout{{"Instance", {{"ClassDescriptor", descriptor}, {"ClassName", className},
                            {"ChildrenStart", children}, {"ChildrenEnd", 8}, {"Parent", parents[0]},
                            {"Name", nested < 0 ? nameField : static_cast<std::uintptr_t>(nested)}}}};
                        if (nested >= 0) layout["Instance"]["NameContainer"] = nameField;
                        if (std::find(matches.begin(), matches.end(), layout) == matches.end()) matches.push_back(std::move(layout));
                        if (nested < 0) break;
                    }
                }
            }
        }
    }
    return matches.size() == 1 ? std::optional<OffsetMap>(matches.front()) : std::nullopt;
}

inline OffsetMap discover(const Process& process, const std::atomic<bool>& stopped) {
    Probe probe{process, stopped};
    auto image = sections(probe);
    auto tables = datamodel_vtables(probe, image);
    if (tables.empty()) throw std::runtime_error("DataModel RTTI not found");
    std::vector<std::pair<std::uintptr_t, OffsetMap>> matches;
    for (const auto& section : image) {
        if (!section.writable) continue;
        for (std::size_t pos = 0; pos + 8 <= section.data.size(); pos += 8) {
            if (!(pos % 65536)) probe.check();
            std::uintptr_t root;
            std::memcpy(&root, section.data.data() + pos, 8);
            if (root < 0x10000 || root >= 0x0000800000000000ULL || root % 8) continue;
            if (std::find(tables.begin(), tables.end(), probe.pointer(root)) == tables.end()) continue;
            auto candidates = probe.bytes(root, 0x400);
            if (candidates.size() != 0x400) continue;
            for (int field = -1; field < 0x400; field += field < 0 ? 1 : 8) {
                std::uintptr_t dm = root;
                if (field >= 0) std::memcpy(&dm, candidates.data() + field, 8);
                if (field >= 0 && std::find(tables.begin(), tables.end(), probe.pointer(dm)) == tables.end()) continue;
                auto layout = instance_layout(probe, dm);
                if (!layout) continue;
                if (field < 0) (*layout)["DataModel"]["Pointer"] = section.rva + pos;
                else {
                    (*layout)["FakeDataModel"]["Pointer"] = section.rva + pos;
                    (*layout)["FakeDataModel"]["RealDataModel"] = field;
                }
                matches.emplace_back(dm, std::move(*layout));
            }
        }
    }
    if (matches.empty() || std::any_of(matches.begin(), matches.end(), [&](const auto& match) { return match.first != matches.front().first; }))
        throw std::runtime_error("DataModel root is missing or ambiguous");
    auto direct = std::find_if(matches.begin(), matches.end(), [](const auto& match) { return match.second.count("DataModel"); });
    return direct != matches.end() ? direct->second : matches.front().second;
}

}
