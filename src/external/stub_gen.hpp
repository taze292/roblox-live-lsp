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

struct Export {
    std::string name;
    uint8_t     numparams  = 0;
    uint8_t     isvararg   = 0;
    bool        has_types  = false;
    std::vector<std::string> param_types;
};

inline bool overwrites_reg_a(LuauOpcode op) {
    switch (op) {
        case LOP_NOP:
        case LOP_BREAK:
        case LOP_SETGLOBAL:
        case LOP_SETUPVAL:
        case LOP_CLOSEUPVALS:
        case LOP_SETTABLE:
        case LOP_SETTABLEKS:
        case LOP_SETTABLEN:
        case LOP_RETURN:
        case LOP_JUMP:
        case LOP_JUMPBACK:
        case LOP_JUMPIF:
        case LOP_JUMPIFEQ:
        case LOP_JUMPIFLE:
        case LOP_JUMPIFLT:
        case LOP_JUMPIFNOTEQ:
        case LOP_JUMPIFNOTLE:
        case LOP_JUMPIFNOTLT:
        case LOP_SETLIST:
        case LOP_JUMPX:
        case LOP_FASTCALL:
        case LOP_COVERAGE:
        case LOP_CAPTURE:
        case LOP_FASTCALL1:
        case LOP_FASTCALL2:
        case LOP_FASTCALL2K:
        case LOP_FASTCALL3:
        case LOP_SETUDATAKS:
        case LOP_NEWCLASSMEMBER:
            return false;
        default:
            return true;
    }
}

inline std::vector<Export> extract_exports(const bc::LuauBytecode& bc_data) {
    if (bc_data.main_proto >= bc_data.protos.size()) return {};

    const bc::Proto& main = bc_data.protos[bc_data.main_proto];
    std::vector<Export> exports;

    std::vector<std::optional<uint32_t>> reg_proto(256, std::nullopt);

    const auto& code = main.code;
    size_t n = code.size();

    for (size_t i = 0; i < n; ) {
        uint32_t insn  = code[i];
        auto op = LuauOpcode(LUAU_INSN_OP(insn));
        uint8_t A = LUAU_INSN_A(insn);
        int16_t D = LUAU_INSN_D(insn);
        size_t length = Luau::getOpLength(op);
        if (length > n - i) return {};

        uint32_t aux = (length == 2) ? code[i + 1] : 0;

        if (op == LOP_NEWCLOSURE) {

            uint16_t child_local_idx = static_cast<uint16_t>(D);
            if (child_local_idx < main.child_ids.size()) {
                uint32_t global_proto_id = main.child_ids[child_local_idx];
                reg_proto[A] = global_proto_id;
            }

            i++;
            while (i < n && LUAU_INSN_OP(code[i]) == LOP_CAPTURE) {
                i++;
            }
            continue;
        }

        if (op == LOP_DUPCLOSURE) {

            uint16_t kid = static_cast<uint16_t>(D);
            if (kid < main.constants.size() &&
                main.constants[kid].type == LBC_CONSTANT_CLOSURE) {
                uint32_t proto_id = main.constants[kid].index;
                reg_proto[A] = proto_id;
            }

            i++;
            while (i < n && LUAU_INSN_OP(code[i]) == LOP_CAPTURE) {
                i++;
            }
            continue;
        }

        if (op == LOP_SETTABLEKS) {
            uint32_t key_kid = aux;
            if (key_kid < main.constants.size() &&
                main.constants[key_kid].type == LBC_CONSTANT_STRING) {

                std::string export_name = bc_data.str(main.constants[key_kid].index);
                if (!export_name.empty() && reg_proto[A].has_value()) {
                    uint32_t proto_id = *reg_proto[A];
                    if (proto_id < bc_data.protos.size()) {
                        const bc::Proto& fp = bc_data.protos[proto_id];
                        Export ex;
                        ex.name       = export_name;
                        ex.numparams  = fp.numparams;
                        ex.isvararg   = fp.isvararg;
                        ex.has_types  = fp.param_types.has_value();
                        if (fp.param_types) {
                            for (uint8_t pt : *fp.param_types) {
                                ex.param_types.push_back(bc_data.type_name(pt));
                            }
                        }
                        exports.push_back(std::move(ex));
                    }
                }
            }
        }

        if (op != LOP_NEWCLOSURE && op != LOP_DUPCLOSURE && overwrites_reg_a(op)) {
            reg_proto[A] = std::nullopt;
        }

        i += length;
    }

    return exports;
}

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

        if (ex.isvararg) {
            if (!first) out << ", ";
            out << "...: any";
        }

        out << ") end\n";
    }

    out << "\nreturn module\n";
    return out.str();
}

inline std::string write_stub(const std::string& stub_dir,
                               const std::string& script_name,
                               std::uintptr_t     address,
                               const std::string& content) {
    namespace fs = std::filesystem;
    try {
        fs::create_directories(stub_dir);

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

inline std::string process_module_script(const std::vector<uint8_t>& encrypted_bytes,
                                          const std::string& script_name,
                                          std::uintptr_t     address,
                                          const std::string& stub_dir) {
    if (stub_dir.empty() || encrypted_bytes.empty()) return {};

    auto bc_data = bc::decode_and_parse(encrypted_bytes);
    if (!bc_data) return {};

    auto exports = extract_exports(*bc_data);
    if (exports.empty()) return {};

    std::string content  = generate_stub(script_name, exports);
    return write_stub(stub_dir, script_name, address, content);
}

}
