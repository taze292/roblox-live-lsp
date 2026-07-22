// sourcemap.hpp — builds a luau-lsp compatible sourcemap.json from the live DM
// Spec: https://github.com/JohnnyMorganz/luau-lsp/blob/main/docs/sourcemap.md
#pragma once

#include "instance.hpp"
#include "stub_gen.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_set>

// Classes that are scripts and can have bytecode attached as stubs
static const std::unordered_set<std::string> kScriptClasses = {
    "Script", "LocalScript", "ModuleScript"
};

// Classes too large / irrelevant to recurse into deeply for the LSP tree.
// Workspace terrain and physics internals bloat the sourcemap for no benefit.
static const std::unordered_set<std::string> kSkipChildren = {
    "Terrain"
};

// JSON escape a string (minimal — only what appears in Roblox names)
static std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"')  { out += "\\\""; }
        else if (c == '\\') { out += "\\\\"; }
        else if (c == '\n') { out += "\\n"; }
        else if (c == '\r') { out += "\\r"; }
        else if (c == '\t') { out += "\\t"; }
        else                { out += c; }
    }
    return out;
}

// Forward declaration
static void write_node(std::ostringstream& out, const RBXInstance& inst,
                       int depth, const std::string& stubDir,
                       bool emitStubs,
                       const std::string& nameOverride = "");

// ---------------------------------------------------------------------------
// Class overrides — mirror ClassNameOverrides in lsp_connector.lua
// ---------------------------------------------------------------------------

// Players override: write all real children, then append a "LocalPlayer" alias.
// Mirrors: local LPInstanceTree = ConstructInstanceTree(LocalPlayer)
//          LPInstanceTree.Name = "LocalPlayer"
static void write_players_override(std::ostringstream& out, const RBXInstance& inst,
                                   int depth, const std::string& stubDir, bool emitStubs);

// Player override: write all real children, then append a "Character" alias.
// Mirrors: if player.Character then ... CharacterInstanceTree.Name = "Character"
static void write_player_override(std::ostringstream& out, const RBXInstance& inst,
                                  int depth, const std::string& stubDir, bool emitStubs);

// ---------------------------------------------------------------------------
// Core node writer
// ---------------------------------------------------------------------------
static void write_node(std::ostringstream& out, const RBXInstance& inst,
                       int depth, const std::string& stubDir,
                       bool emitStubs, const std::string& nameOverride)
{
    std::string indent(depth * 2, ' ');
    std::string name      = nameOverride.empty() ? inst.Name() : nameOverride;
    std::string className = inst.ClassName();

    out << indent << "{\n";
    out << indent << "  \"name\": \""      << json_escape(name)      << "\",\n";
    out << indent << "  \"className\": \"" << json_escape(className)  << "\",\n";

    // filePaths — point to a stub .d.luau if this is a ModuleScript and stubs are enabled
    out << indent << "  \"filePaths\": [";
    if (emitStubs && className == "ModuleScript" && !inst.is_under_core_gui_or_packages()) {
        try {
            auto raw_bytes = inst.RawBytecode();
            if (!raw_bytes.empty()) {
                std::string stub_path = stub::process_module_script(raw_bytes, name, inst.addr, stubDir);
                if (!stub_path.empty()) {
                    std::filesystem::path p(stub_path);
                    std::string esc_path = std::filesystem::absolute(p).generic_string();
                    out << "\"" << json_escape(esc_path) << "\"";
                }
            }
        } catch (...) {
            // Silence all stub generation exceptions
        }
    }
    out << "],\n";

    // children — dispatch to class-specific overrides where applicable
    out << indent << "  \"children\": [";

    if (className == "Players") {
        write_players_override(out, inst, depth, stubDir, emitStubs);
    } else if (className == "Player") {
        write_player_override(out, inst, depth, stubDir, emitStubs);
    } else if (!kSkipChildren.count(className)) {
        auto children = inst.GetChildren();
        if (!children.empty()) {
            out << "\n";
            for (std::size_t i = 0; i < children.size(); ++i) {
                write_node(out, children[i], depth + 2, stubDir, emitStubs);
                if (i + 1 < children.size()) out << ",";
                out << "\n";
            }
            out << indent << "  ";
        }
    }

    out << "]\n";
    out << indent << "}";
}

// ---------------------------------------------------------------------------
// Players override implementation
// ---------------------------------------------------------------------------
static void write_players_override(std::ostringstream& out, const RBXInstance& inst,
                                   int depth, const std::string& stubDir, bool emitStubs)
{
    // Gather real children
    auto children = inst.GetChildren();

    // Find LocalPlayer: Players["LocalPlayer"] is a pointer at offset Player.LocalPlayer (304)
    std::uintptr_t lpAddr = 0;
    try {
        lpAddr = inst.proc->read_ptr(inst.addr + offset("Player", "LocalPlayer"));
    } catch (...) {}

    bool hasLocalPlayer = (lpAddr != 0);
    bool hasChildren    = !children.empty();

    if (!hasChildren && !hasLocalPlayer) return;

    out << "\n";
    std::size_t written = 0;
    std::size_t total   = children.size() + (hasLocalPlayer ? 1 : 0);

    // Real children
    for (auto& child : children) {
        write_node(out, child, depth + 2, stubDir, emitStubs);
        if (written + 1 < total) out << ",";
        out << "\n";
        ++written;
    }

    // LocalPlayer alias — same node, name overridden to "LocalPlayer"
    if (hasLocalPlayer) {
        RBXInstance lp{lpAddr, inst.proc};
        write_node(out, lp, depth + 2, stubDir, emitStubs, "LocalPlayer");
        out << "\n";
    }

    out << std::string(depth * 2, ' ') << "  ";
}

// ---------------------------------------------------------------------------
// Player override implementation
// ---------------------------------------------------------------------------
static void write_player_override(std::ostringstream& out, const RBXInstance& inst,
                                  int depth, const std::string& stubDir, bool emitStubs)
{
    auto children = inst.GetChildren();

    // Character model: Player["ModelInstance"] at offset Player.ModelInstance (664)
    std::uintptr_t charAddr = 0;
    try {
        charAddr = inst.proc->read_ptr(inst.addr + offset("Player", "ModelInstance"));
    } catch (...) {}

    bool hasCharacter = (charAddr != 0);
    bool hasChildren  = !children.empty();

    if (!hasChildren && !hasCharacter) return;

    out << "\n";
    std::size_t written = 0;
    std::size_t total   = children.size() + (hasCharacter ? 1 : 0);

    // Real children
    for (auto& child : children) {
        write_node(out, child, depth + 2, stubDir, emitStubs);
        if (written + 1 < total) out << ",";
        out << "\n";
        ++written;
    }

    // Character alias — same node, name overridden to "Character"
    if (hasCharacter) {
        RBXInstance character{charAddr, inst.proc};
        write_node(out, character, depth + 2, stubDir, emitStubs, "Character");
        out << "\n";
    }

    out << std::string(depth * 2, ' ') << "  ";
}

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------
inline std::string build_sourcemap(const RBXInstance& datamodel,
                                   const std::string& stubDir = "",
                                   bool emitStubs = false)
{
    std::ostringstream out;
    write_node(out, datamodel, 0, stubDir, emitStubs);
    return out.str();
}
