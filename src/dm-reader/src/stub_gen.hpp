// stub_gen.hpp — extracts ModuleScript exports from a parsed LuauBytecode blob
// and emits .d.luau declaration stubs for luau-lsp.
//
// Export detection strategy:
//   In the main proto, scan instructions for SETTABLEKS sequences where:
//     - The AUX word contains a string constant index (the export name)
//     - The value register (B) was loaded by a preceding NEWCLOSURE or DUPCLOSURE
//   For each such export, look up the child proto to get numparams, isvararg,
//   and optional TypeInfo (only present when compiled with --!native).
//   Fall back to `any`-typed stubs for scripts without type info.
#pragma once

#include "bytecode.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace stub {

// ---------------------------------------------------------------------------
// One exported function/value
// ---------------------------------------------------------------------------
struct Export {
    std::string name;
    uint8_t     numparams  = 0;
    uint8_t     isvararg   = 0;
    bool        has_types  = false;
    std::vector<std::string> param_types;
};

// ---------------------------------------------------------------------------
// Returns true if the opcode overwrites register A.
// ---------------------------------------------------------------------------
inline bool overwrites_reg_a(uint8_t op) {
    switch (op) {
        case 0:  // LOP_NOP
        case 1:  // LOP_BREAK
        case 8:  // LOP_SETGLOBAL
        case 10: // LOP_SETUPVAL
        case 11: // LOP_CLOSEUPVALS
        case 14: // LOP_SETTABLE
        case 16: // LOP_SETTABLEKS
        case 18: // LOP_SETTABLEN
        case 22: // LOP_RETURN
        case 23: // LOP_JUMP
        case 24: // LOP_JUMPIF
        case 25: // LOP_JUMPIFNOT
        case 27: // LOP_JUMPIFEQ
        case 28: // LOP_JUMPIFLE
        case 29: // LOP_JUMPIFLT
        case 30: // LOP_JUMPIFNOTEQ
        case 31: // LOP_JUMPIFNOTLE
        case 32: // LOP_JUMPIFNOTLT
        case 55: // LOP_SETLIST
        case 67: // LOP_JUMPX
        case 68: // LOP_FASTCALL
        case 69: // LOP_COVERAGE
        case 70: // LOP_CAPTURE
        case 73: // LOP_FASTCALL1
        case 74: // LOP_FASTCALL2
        case 75: // LOP_FASTCALL2K
        case 60: // LOP_FASTCALL3
        case 84: // LOP_SETUDATAKS
        case 86: // LOP_NEWCLASSMEMBER
            return false;
        default:
            return true;
    }
}

// ---------------------------------------------------------------------------
// Find exports in the main proto by scanning SETTABLEKS instructions.
// Pattern: SETTABLEKS A=val_reg B=table_reg C=slot AUX=key_const_idx
//   where val_reg was set by NEWCLOSURE (or DUPCLOSURE) → look up that proto.
// ---------------------------------------------------------------------------
inline std::vector<Export> extract_exports(const bc::LuauBytecode& bc_data, const std::string& script_name = "") {
    (void)script_name;
    if (bc_data.main_proto >= bc_data.protos.size()) return {};

    const bc::Proto& main = bc_data.protos[bc_data.main_proto];
    std::vector<Export> exports;

    // Track which register holds the result of the most recent NEWCLOSURE/DUPCLOSURE.
    // reg_proto[reg] = proto_id in flat list
    std::vector<std::optional<uint32_t>> reg_proto(256, std::nullopt);

    const auto& code = main.code;
    size_t n = code.size();

    for (size_t i = 0; i < n; ) {
        uint32_t insn  = code[i];
        uint8_t  op    = insn & 0xFF;
        uint8_t  A     = (insn >> 8)  & 0xFF;
        uint8_t  B     = (insn >> 16) & 0xFF; (void)B;
        uint8_t  C     = (insn >> 24) & 0xFF; (void)C;
        int16_t  D     = static_cast<int16_t>(insn >> 16);

        uint32_t aux = (i + 1 < n && bc::has_aux(op)) ? code[i + 1] : 0;

        if (op == bc::LOP_NEWCLOSURE) {
            // AD format: A=dst_reg, D=child_proto_id (into this proto's child_ids)
            uint16_t child_local_idx = static_cast<uint16_t>(D);
            if (child_local_idx < main.child_ids.size()) {
                uint32_t global_proto_id = main.child_ids[child_local_idx];
                if (A < 256) reg_proto[A] = global_proto_id;
            }
            // Skip NEWCLOSURE + however many CAPTURE instructions follow
            i++;
            while (i < n && (code[i] & 0xFF) == bc::LOP_CAPTURE) {
                i++;
            }
            continue;
        }

        if (op == bc::LOP_DUPCLOSURE) {
            // AD: A=dst, D=const_idx (into constant pool — a Closure constant)
            uint16_t kid = static_cast<uint16_t>(D);
            if (kid < main.constants.size() &&
                main.constants[kid].kind == bc::Constant::Kind::Closure) {
                uint32_t proto_id = main.constants[kid].closure_idx;
                if (A < 256) reg_proto[A] = proto_id;
            }
            // Skip DUPCLOSURE + however many CAPTURE instructions follow
            i++;
            while (i < n && (code[i] & 0xFF) == bc::LOP_CAPTURE) {
                i++;
            }
            continue;
        }

        // SETTABLEKS: A=val_reg, B=table_reg, C=slot; AUX=key_const_idx
        if (op == bc::LOP_SETTABLEKS && bc::has_aux(op)) {
            uint32_t key_kid = aux; // constant index for the key string
            if (key_kid < main.constants.size() &&
                main.constants[key_kid].kind == bc::Constant::Kind::String) {

                std::string export_name = bc_data.str(main.constants[key_kid].string_idx);
                if (!export_name.empty() && A < 256 && reg_proto[A].has_value()) {
                    uint32_t proto_id = *reg_proto[A];
                    if (proto_id < bc_data.protos.size()) {
                        const bc::Proto& fp = bc_data.protos[proto_id];
                        Export ex;
                        ex.name       = export_name;
                        ex.numparams  = fp.numparams;
                        ex.isvararg   = fp.isvararg;
                        ex.has_types  = fp.func_types.has_value();
                        if (ex.has_types && fp.func_types) {
                            for (uint8_t pt : fp.func_types->param_types) {
                                ex.param_types.push_back(bc_data.type_name(pt));
                            }
                        }
                        exports.push_back(std::move(ex));
                    }
                }
            }
        }

        // Clear register A if overwritten by any other instruction
        if (op != bc::LOP_NEWCLOSURE && op != bc::LOP_DUPCLOSURE && overwrites_reg_a(op)) {
            if (A < 256) reg_proto[A] = std::nullopt;
        }

        i += bc::has_aux(op) ? 2 : 1;
    }

    return exports;
}

// ---------------------------------------------------------------------------
// UTC timestamp string
// ---------------------------------------------------------------------------
inline std::string utc_timestamp() {
    auto now  = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    struct tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    std::ostringstream ss;
    ss << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return ss.str();
}

// ---------------------------------------------------------------------------
// Generate the .d.luau content for a ModuleScript
// ---------------------------------------------------------------------------
inline std::string generate_stub(const std::string& script_name,
                                  const std::vector<Export>& exports) {
    std::ostringstream out;

    out << "--[[\n";
    out << "    Generated at " << utc_timestamp() << "\n";
    out << "    Source: " << script_name << "\n";
    out << "    This file is not intended to be modified.\n";
    out << "]]\n\n";
    out << "local module = {}\n\n";

    for (const auto& ex : exports) {
        out << "function module." << ex.name << "(";

        // Build parameter list
        bool first = true;
        for (int i = 0; i < static_cast<int>(ex.numparams); ++i) {
            if (!first) out << ", ";
            out << "arg" << (i + 1) << ": ";
            if (ex.has_types && i < static_cast<int>(ex.param_types.size())) {
                out << ex.param_types[i];
            } else {
                out << "any";
            }
            first = false;
        }

        // Vararg
        if (ex.isvararg) {
            if (!first) out << ", ";
            out << "...: any";
        }

        out << ") end\n";
    }

    out << "\nreturn module\n";
    return out.str();
}

// ---------------------------------------------------------------------------
// Write a .d.luau stub file.
// Returns the absolute path written, or empty on failure.
// Filename: stubDir / ScriptName-AddressDecimal.d.luau
// ---------------------------------------------------------------------------
inline std::string write_stub(const std::string& stub_dir,
                               const std::string& script_name,
                               std::uintptr_t     address,
                               const std::string& content) {
    namespace fs = std::filesystem;
    try {
        fs::create_directories(stub_dir);

        // sanitise name — replace characters invalid in filenames
        std::string safe_name = script_name;
        for (char& c : safe_name)
            if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
                c == '"' || c == '<'  || c == '>' || c == '|')
                c = '_';

        std::string filename = safe_name + "-" + std::to_string(address) + ".d.luau";
        std::string full_path = (fs::path(stub_dir) / filename).string();

        std::ofstream f(full_path, std::ios::out | std::ios::trunc);
        if (!f) return {};
        f << content;
        return full_path;
    } catch (...) {
        return {};
    }
}

// ---------------------------------------------------------------------------
// Full pipeline: given a ModuleScript's raw encrypted bytecode bytes,
// decrypt → decompress → parse → extract exports → generate stub → write file.
// Returns the path to the written stub, or empty string on failure.
// ---------------------------------------------------------------------------
inline std::string process_module_script(const std::vector<uint8_t>& encrypted_bytes,
                                          const std::string& script_name,
                                          std::uintptr_t     address,
                                          const std::string& stub_dir) {
    if (stub_dir.empty() || encrypted_bytes.empty()) return {};

    auto raw = bc::decode_bytecode(encrypted_bytes);
    if (!raw) return {};

    auto bc_data = bc::parse_luau_bytecode(*raw);
    if (!bc_data) return {};



    auto exports = extract_exports(*bc_data, script_name);
    if (exports.empty()) return {};

    std::string content  = generate_stub(script_name, exports);
    return write_stub(stub_dir, script_name, address, content);
}

} // namespace stub
