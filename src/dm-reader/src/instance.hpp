// instance.hpp — RBXInstance traversal, ported from RobloxMemoryAPI/instance.py
#pragma once

#include "memory.hpp"
#include "offsets.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// RBXInstance
// Mirrors the Python RBXInstance class. Every property read goes through the
// Process which issues NtReadVirtualMemory internally.
// ---------------------------------------------------------------------------
struct RBXInstance {
    std::uintptr_t addr = 0;
    const Process* proc = nullptr;

    RBXInstance() = default;
    RBXInstance(std::uintptr_t a, const Process* p) : addr(a), proc(p) {}

    bool valid() const { return addr != 0 && proc != nullptr; }

    // New layouts store the string in a NameContainer; older layouts store a pointer directly on the Instance.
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

    // ClassName — pointer chain: Instance["ClassDescriptor"] -> Instance["ClassName"]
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

    // GetChildren — mirrors the Python vector<RBXInstance> traversal
    // Layout: Instance["ChildrenStart"] -> pointer to first 0x10-stride slot
    //         ChildrenEnd offset gives pointer past last slot
    std::vector<RBXInstance> GetChildren() const {
        std::vector<RBXInstance> out;

        auto childrenPtr = proc->read_ptr(addr, offset("Instance", "ChildrenStart"));
        if (!childrenPtr) return out;

        auto start = proc->read_ptr(childrenPtr);
        auto end   = proc->read_ptr(childrenPtr, offset("Instance", "ChildrenEnd"));

        if (!start || end < start || (end - start) > 0x10000 * 0x10)
            return out; // sanity cap

        for (std::uintptr_t slot = start; slot < end; slot += 0x10) {
            auto child = proc->read_ptr(slot);
            if (child) out.push_back(RBXInstance{child, proc});
        }
        return out;
    }

    // Recursive descent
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

    // Script bytecode — raw encrypted bytes from memory
    // Mirrors RBXInstance.RawBytecode in Python.
    // Returns empty if not a script class or bytecode pointer is null.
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

        auto bcPtr = proc->read_ptr(addr, bcOffset);
        if (!bcPtr) return {};

        auto contentPtr = proc->read_ptr(bcPtr, offset("ByteCode", "Pointer"));
        auto size       = proc->read<int32_t>(bcPtr + offset("ByteCode", "Size"));

        if (!contentPtr || size <= 0 || size > 32 * 1024 * 1024) return {};

        auto raw = proc->read_bytes(contentPtr, static_cast<std::size_t>(size));
        return raw;
    }

    bool operator==(const RBXInstance& o) const { return addr == o.addr; }
};

// ---------------------------------------------------------------------------
// DataModel finder
// Mirrors DataModel.refresh_datamodel() — walks VisualEngine -> FakeDataModel
// -> RealDataModel, validates ClassName == "DataModel".
// ---------------------------------------------------------------------------
inline std::optional<RBXInstance> find_datamodel(const Process& proc) {
    // VisualEngine is found via a static offset from the module base
    auto vePtr = proc.read_ptr(proc.base + offset("VisualEngine", "Pointer"));
    if (!vePtr) return std::nullopt;

    auto fakePtr = proc.read_ptr(vePtr, offset("VisualEngine", "FakeDataModel"));
    if (!fakePtr) return std::nullopt;

    auto realPtr = proc.read_ptr(fakePtr, offset("FakeDataModel", "RealDataModel"));
    if (!realPtr) return std::nullopt;

    RBXInstance dm{realPtr, &proc};
    if (dm.ClassName() != "DataModel") return std::nullopt;
    return dm;
}

// ---------------------------------------------------------------------------
// LuaApp / in-game detection
// Mirrors DataModel.is_lua_app() from the Python reference:
//   PlaceId == 0 && GameId == 0 && Name == "LuaApp"
// When true the player is on the home screen, not inside a game.
// ---------------------------------------------------------------------------
inline bool is_lua_app(const RBXInstance& dm) {
    try {
        auto placeId = dm.proc->read<std::int64_t>(dm.addr + offset("DataModel", "PlaceId"));
        auto gameId  = dm.proc->read<std::int64_t>(dm.addr + offset("DataModel", "GameId"));
        if (placeId != 0 || gameId != 0) return false;
        return dm.Name() == "LuaApp";
    } catch (...) {
        return false;
    }
}
