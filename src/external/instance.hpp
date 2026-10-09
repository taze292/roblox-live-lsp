#pragma once

#include "memory.hpp"
#include "offsets.hpp"
#include "bytecode.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

struct RBXInstance {
    std::uintptr_t addr = 0;
    const Process* proc = nullptr;

    RBXInstance() = default;
    RBXInstance(std::uintptr_t a, const Process* p) : addr(a), proc(p) {}

    bool valid() const { return addr != 0 && proc != nullptr; }

    std::string Name() const {
        auto instanceOffsets = g_offsets.find("Instance");
        if (instanceOffsets != g_offsets.end()) {
            auto nameContainerOffset = instanceOffsets->second.find("NameContainer");
            if (nameContainerOffset != instanceOffsets->second.end()) {
                try {
                    auto nameContainer = proc->read_ptr(addr, nameContainerOffset->second);
                    if (!nameContainer) return "invalid_str";
                    return proc->read_string(nameContainer + offset("Instance", "Name"));
                } catch (...) {
                    return "invalid_str";
                }
            }
        }

        auto ptr = proc->read_ptr(addr, offset("Instance", "Name"));
        return proc->read_string(ptr);
    }

    std::string ClassName() const {
        auto desc = proc->read_ptr(addr, offset("Instance", "ClassDescriptor"));
        auto namePtr = proc->read_ptr(desc, offset("Instance", "ClassName"));
        return proc->read_string(namePtr);
    }

    std::optional<RBXInstance> Parent() const {
        auto ptr = proc->read_ptr(addr, offset("Instance", "Parent"));
        if (!ptr) return std::nullopt;
        return RBXInstance{ptr, proc};
    }

    bool is_under_core_gui_or_packages() const {
        std::optional<RBXInstance> current = Parent();
        while (current && current->valid()) {
            std::string cls = current->ClassName();
            std::string name = current->Name();
            if (cls == "CoreGui" || cls == "CorePackages" || name == "CoreGui" || name == "CorePackages") {
                return true;
            }
            current = current->Parent();
        }
        return false;
    }

    std::string GetFullName() const {
        std::string result = Name();
        std::optional<RBXInstance> current = Parent();
        while (current && current->valid() && current->ClassName() != "DataModel") {
            result = current->Name() + "/" + result;
            current = current->Parent();
        }
        return result;
    }

    std::vector<RBXInstance> GetChildren() const {
        std::vector<RBXInstance> out;

        auto childrenPtr = proc->read_ptr(addr, offset("Instance", "ChildrenStart"));
        if (!childrenPtr) return out;

        auto start = proc->read_ptr(childrenPtr);
        auto end   = proc->read_ptr(childrenPtr, offset("Instance", "ChildrenEnd"));

        if (!start || end < start || (end - start) > 0x10000 * 0x10)
            return out;

        for (std::uintptr_t slot = start; slot < end; slot += 0x10) {
            auto child = proc->read_ptr(slot);
            if (child) out.push_back(RBXInstance{child, proc});
        }
        return out;
    }

    std::vector<RBXInstance> GetDescendants() const {
        std::vector<RBXInstance> out;
        for (auto& child : GetChildren()) {
            out.push_back(child);
            auto desc = child.GetDescendants();
            out.insert(out.end(), desc.begin(), desc.end());
        }
        return out;
    }

    std::optional<RBXInstance> FindFirstChild(const std::string& name, bool recursive = false) const {
        for (auto& child : GetChildren()) {
            if (child.Name() == name) return child;
        }
        if (recursive) {
            for (auto& child : GetChildren()) {
                auto found = child.FindFirstChild(name, true);
                if (found) return found;
            }
        }
        return std::nullopt;
    }

    std::optional<RBXInstance> FindFirstChildOfClass(const std::string& cls) const {
        for (auto& child : GetChildren())
            if (child.ClassName() == cls) return child;
        return std::nullopt;
    }

    std::vector<std::uint8_t> RawBytecode() const {
        std::string cls = ClassName();
        std::uintptr_t bcOffset = 0;

        if (cls == "LocalScript")
            bcOffset = offset("LocalScript", "ByteCode");
        else if (cls == "ModuleScript")
            bcOffset = offset("ModuleScript", "ByteCode");
        else if (cls == "Script")
            bcOffset = offset("Script", "ByteCode");
        else
            return {};

        if (!bcOffset) return {};
        return RawBytecode(bcOffset, offset("ByteCode", "Pointer"), offset("ByteCode", "Size"));
    }

    std::vector<std::uint8_t> RawBytecode(std::uintptr_t bcOffset, std::uintptr_t dataOffset, std::uintptr_t sizeOffset) const {
        auto bcPtr = proc->read_ptr(addr, bcOffset);
        if (!bcPtr) return {};

        auto contentPtr = proc->read_ptr(bcPtr, dataOffset);
        auto size       = proc->read<std::size_t>(bcPtr + sizeOffset);

        if (!contentPtr || size < 8 || size > 32 * 1024 * 1024) return {};

        auto raw = proc->read_bytes(contentPtr, size);
        if (raw.size() != size) return {};
        return raw;
    }

    bool operator==(const RBXInstance& o) const { return addr == o.addr; }
};

inline std::optional<std::pair<std::uintptr_t, std::uintptr_t>> find_module_bytecode_layout(
    const RBXInstance& first, const RBXInstance& second) {
    std::optional<std::pair<std::uintptr_t, std::uintptr_t>> result;
    for (std::uintptr_t moduleOffset = 8; moduleOffset < 0x200; moduleOffset += 8) {
        for (std::uintptr_t dataOffset = 0; dataOffset < 0x40; dataOffset += 8) {
            try {
                auto firstCode = bc::decode_and_parse(first.RawBytecode(moduleOffset, dataOffset, dataOffset + 0x10));
                if (!firstCode || firstCode->protos[firstCode->main_proto].code.empty()) continue;
                auto secondCode = bc::decode_and_parse(second.RawBytecode(moduleOffset, dataOffset, dataOffset + 0x10));
                if (!secondCode || secondCode->protos[secondCode->main_proto].code.empty()) continue;
                if (result) return std::nullopt;
                result = {moduleOffset, dataOffset};
            } catch (const std::exception&) {}
        }
    }
    return result;
}

inline std::optional<RBXInstance> find_datamodel(const Process& proc) {

    std::uintptr_t realPtr = 0;
    if (g_offsets.count("DataModel") && g_offsets.at("DataModel").count("Pointer")) {
        realPtr = proc.read_ptr(proc.base + offset("DataModel", "Pointer"));
    } else if (g_offsets.count("FakeDataModel") && g_offsets.at("FakeDataModel").count("Pointer")) {
        auto fakePtr = proc.read_ptr(proc.base + offset("FakeDataModel", "Pointer"));
        if (fakePtr) realPtr = proc.read_ptr(fakePtr, offset("FakeDataModel", "RealDataModel"));
    } else {
        auto vePtr = proc.read_ptr(proc.base + offset("VisualEngine", "Pointer"));
        if (!vePtr) return std::nullopt;
        auto fakePtr = proc.read_ptr(vePtr, offset("VisualEngine", "FakeDataModel"));
        if (fakePtr) realPtr = proc.read_ptr(fakePtr, offset("FakeDataModel", "RealDataModel"));
    }
    if (!realPtr) return std::nullopt;

    RBXInstance dm{realPtr, &proc};
    if (dm.ClassName() != "DataModel") return std::nullopt;
    return dm;
}

inline bool is_lua_app(const RBXInstance& dm) {
    try {
        if (dm.Name() == "LuaApp") return true;
        auto placeId = dm.proc->read<std::int64_t>(dm.addr + offset("DataModel", "PlaceId"));
        auto gameId  = dm.proc->read<std::int64_t>(dm.addr + offset("DataModel", "GameId"));
        if (placeId != 0 || gameId != 0) return false;
        return dm.Name() == "LuaApp";
    } catch (...) {
        return false;
    }
}
