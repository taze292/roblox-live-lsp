#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"
#include "Luau/BytecodeWire.h"

#include <zstd.h>

namespace bc {

struct Constant {
    uint8_t type = LBC_CONSTANT_NIL;
    uint32_t index = 0;
};

struct Proto {
    uint8_t numparams = 0;
    uint8_t isvararg = 0;
    std::optional<std::vector<uint8_t>> param_types;
    std::vector<uint32_t> code;
    size_t code_offset = 0;
    std::vector<Constant> constants;
    std::vector<uint32_t> child_ids;
};

struct LuauBytecode {
    uint8_t version      = 0;
    uint8_t type_version = 0;

    std::vector<std::string> strings;

    std::unordered_map<uint8_t, std::string> userdata_types;

    std::vector<Proto> protos;
    uint32_t           main_proto = 0;

    const std::string& str(uint32_t idx) const {
        static const std::string empty;
        if (idx == 0 || idx > static_cast<uint32_t>(strings.size())) return empty;
        return strings[idx - 1];
    }

    std::string type_name(uint8_t t) const;
};

struct Reader {
    const uint8_t* data;
    size_t         size;
    size_t         pos = 0;

    bool can_read(size_t n) const { return pos <= size && n <= size - pos; }

    template<typename T>
    T read() {
        if (!can_read(sizeof(T))) throw std::runtime_error("bytecode truncated");
        return Luau::read<T>(reinterpret_cast<const char*>(data), pos);
    }

    uint64_t varint(unsigned bits = 32) {
        size_t end = pos;
        for (unsigned shift = 0; shift < bits; shift += 7) {
            if (end >= size) throw std::runtime_error("bytecode truncated (varint)");
            uint8_t byte = data[end++];
            if (bits - shift < 7 && (byte & 0x7fu) >= (1u << (bits - shift)))
                throw std::runtime_error("bytecode varint overflow");
            if (!(byte & 0x80))
                return bits == 64 ? Luau::readVarInt64(reinterpret_cast<const char*>(data), pos)
                                  : Luau::readVarInt(reinterpret_cast<const char*>(data), pos);
        }
        throw std::runtime_error("bytecode varint overflow");
    }

    size_t count(size_t minimum_size = 1) {
        size_t n = static_cast<size_t>(varint());
        if (n > (size - pos) / minimum_size) throw std::runtime_error("bytecode count exceeds remaining data");
        return n;
    }

    std::string read_bytes(size_t len) {
        if (!can_read(len)) throw std::runtime_error("bytecode truncated (bytes)");
        std::string s(reinterpret_cast<const char*>(data + pos), len);
        pos += len;
        return s;
    }

    std::string sized_string() {
        uint64_t len = varint();
        return (len > 0) ? read_bytes(static_cast<size_t>(len)) : std::string{};
    }

    void skip(size_t n) {
        if (!can_read(n)) throw std::runtime_error("bytecode truncated (skip)");
        pos += n;
    }
};

inline std::string LuauBytecode::type_name(uint8_t t) const {
    bool    optional = (t & LBC_TYPE_OPTIONAL_BIT) != 0;
    uint8_t base     = t & ~LBC_TYPE_OPTIONAL_BIT;

    std::string name;
    switch (base) {
        case LBC_TYPE_NIL:      name = "nil";              break;
        case LBC_TYPE_BOOLEAN:  name = "boolean";          break;
        case LBC_TYPE_NUMBER:   name = "number";           break;
        case LBC_TYPE_STRING:   name = "string";           break;
        case LBC_TYPE_TABLE:    name = "{[any]: any}";     break;
        case LBC_TYPE_FUNCTION: name = "(...any) -> any";  break;
        case LBC_TYPE_THREAD:   name = "thread";           break;
        case LBC_TYPE_USERDATA: name = "Instance";         break;
        case LBC_TYPE_VECTOR:   name = "Vector3";          break;
        case LBC_TYPE_BUFFER:   name = "buffer";           break;
        case LBC_TYPE_INTEGER_DEPRECATED: name = "number"; break;
        case LBC_TYPE_ANY:      name = "any";              break;
        default:

            if (base >= LBC_TYPE_TAGGED_USERDATA_BASE &&
                base <  LBC_TYPE_TAGGED_USERDATA_END) {
                auto it = userdata_types.find(base);
                if (it != userdata_types.end() && !it->second.empty()) {
                    name = it->second;
                } else {
                    name = "Instance";
                }
            } else {
                name = "any";
            }
            break;
    }

    if (optional && name != "any" && name != "nil")
        name += "?";

    return name;
}

inline std::optional<std::vector<uint8_t>> parse_typeinfo_blob(
    const std::string& raw, uint8_t file_type_version)
{
    if (raw.empty()) return std::nullopt;

    const uint8_t* data = reinterpret_cast<const uint8_t*>(raw.data());
    size_t size = raw.size();

    std::string func_bytes;

    if (file_type_version <= 1) {

        func_bytes = raw;
    } else {

        Reader r{data, size};
        uint64_t func_size   = r.varint();
        uint64_t upval_count = r.varint();
        uint64_t local_count = r.varint();

        func_bytes = (func_size > 0) ? r.read_bytes(static_cast<size_t>(func_size))
                                     : std::string{};

        r.skip(static_cast<size_t>(upval_count));

        for (uint64_t i = 0; i < local_count; ++i) {
            r.read<uint8_t>(); r.read<uint8_t>(); r.varint(); r.varint();
        }
    }

    if (func_bytes.size() < 2) return std::nullopt;

    uint8_t tag   = static_cast<uint8_t>(func_bytes[0]);
    if (tag != LBC_TYPE_FUNCTION) return std::nullopt;

    uint8_t count = static_cast<uint8_t>(func_bytes[1]);
    if (func_bytes.size() < size_t(count) + 2) throw std::runtime_error("bytecode truncated (function types)");
    return std::vector<uint8_t>(func_bytes.begin() + 2, func_bytes.begin() + 2 + count);
}

inline Proto parse_proto(Reader& r, uint8_t bc_version, uint8_t type_version) {
    size_t file_size = r.size;
    if (bc_version >= 12) {
        size_t proto_size = r.count();
        r.size = r.pos + proto_size;
    }

    Proto p;
    r.skip(1);
    p.numparams    = r.read<uint8_t>();
    r.skip(1);
    p.isvararg     = r.read<uint8_t>();

    if (bc_version >= 4) {
        r.skip(1);

        uint64_t ti_size = r.varint();
        if (ti_size > 0) {
            std::string ti_raw = r.read_bytes(static_cast<size_t>(ti_size));
            p.param_types = parse_typeinfo_blob(ti_raw, type_version);
        }
    }

    size_t sizecode = r.count(sizeof(uint32_t));
    p.code_offset = r.pos;
    p.code.resize(static_cast<size_t>(sizecode));
    for (size_t i = 0; i < sizecode; ++i)
        p.code[i] = r.read<uint32_t>();

    size_t sizek = r.count();
    p.constants.resize(static_cast<size_t>(sizek));
    for (size_t i = 0; i < sizek; ++i) {
        Constant& c = p.constants[i];
        c.type = r.read<uint8_t>();
        switch (c.type) {
            case LBC_CONSTANT_NIL:
                break;
            case LBC_CONSTANT_BOOLEAN:
                r.skip(1);
                break;
            case LBC_CONSTANT_NUMBER:
                r.skip(sizeof(double));
                break;
            case LBC_CONSTANT_STRING:
            case LBC_CONSTANT_CLOSURE:
                c.index = static_cast<uint32_t>(r.varint());
                break;
            case LBC_CONSTANT_IMPORT:
                r.skip(sizeof(uint32_t));
                break;
            case LBC_CONSTANT_TABLE: {
                uint64_t nkeys = r.varint();
                for (uint64_t k = 0; k < nkeys; ++k) r.varint();
                break;
            }
            case LBC_CONSTANT_VECTOR:
                r.skip(16);
                break;
            case LBC_CONSTANT_VECTORD:
                r.skip(4 * sizeof(double));
                break;
            case LBC_CONSTANT_TABLE_WITH_CONSTANTS: {
                uint64_t nkeys = r.varint();
                for (uint64_t k = 0; k < nkeys; ++k) {
                    r.varint();
                    r.read<int32_t>();
                }
                break;
            }
            case LBC_CONSTANT_INTEGER_DEPRECATED:

                { r.read<uint8_t>(); r.varint(64); }
                break;
            case LBC_CONSTANT_CLASS_SHAPE: {
                r.varint();
                uint64_t propCount   = r.varint();
                uint64_t methodCount = r.varint();
                for (uint64_t k = 0; k < propCount;   ++k) r.varint();
                for (uint64_t k = 0; k < methodCount; ++k) r.varint();
                break;
            }
            default:
                throw std::runtime_error("Unknown constant tag: " + std::to_string(c.type));
        }
    }

    size_t sizep = r.count();
    p.child_ids.resize(static_cast<size_t>(sizep));
    for (size_t i = 0; i < sizep; ++i)
        p.child_ids[i] = static_cast<uint32_t>(r.varint());

    r.varint();
    r.varint();

    if (r.read<uint8_t>() != 0) {
        uint8_t linegaplog2 = r.read<uint8_t>();
        if (linegaplog2 >= 32) throw std::runtime_error("invalid bytecode line gap");
        size_t  sz          = p.code.size();
        r.skip(sz);
        size_t abs_count = (sz == 0) ? 0 : ((sz - 1) >> linegaplog2) + 1;
        r.skip(abs_count * 4);
    }

    if (r.read<uint8_t>() != 0) {
        uint64_t sizel = r.varint();
        for (uint64_t i = 0; i < sizel; ++i) {
            r.varint();
            r.varint();
            r.varint();
            r.read<uint8_t>();
        }
        uint64_t sizeupvals = r.varint();
        for (uint64_t i = 0; i < sizeupvals; ++i)
            r.varint();
    }

    if (bc_version >= 11) {
        uint64_t fb_count = r.varint();
        for (uint64_t i = 0; i < fb_count; ++i) {
            r.read<uint8_t>();
            r.varint();
        }
    }

    if (bc_version >= 12) {
        r.pos = r.size;
        r.size = file_size;
    }

    return p;
}

inline std::optional<LuauBytecode> parse_luau_bytecode(const std::vector<uint8_t>& raw, size_t start = 0, std::vector<uint8_t>* decoded = nullptr) {
    try {
        if (start >= raw.size()) return std::nullopt;

        Reader r{raw.data() + start, raw.size() - start};
        LuauBytecode bc;

        bc.version = r.read<uint8_t>();
        if (bc.version == 0) return std::nullopt;
        if ((bc.version < LBC_VERSION_MIN || bc.version > LBC_VERSION_MAX) && bc.version != LBC_VERSION_CLASSES)
            return std::nullopt;

        if (bc.version >= 4) {
            bc.type_version = r.read<uint8_t>();
            if (bc.type_version < LBC_TYPE_VERSION_MIN || bc.type_version > LBC_TYPE_VERSION_MAX)
                return std::nullopt;
        }

        size_t nstrings = r.count();
        bc.strings.resize(static_cast<size_t>(nstrings));
        for (size_t i = 0; i < nstrings; ++i)
            bc.strings[i] = r.sized_string();

        if (bc.type_version == 3) {
            uint8_t ud_index = r.read<uint8_t>();
            while (ud_index != 0) {
                uint32_t name_ref = static_cast<uint32_t>(r.varint());
                if (ud_index > LBC_TYPE_TAGGED_USERDATA_END - LBC_TYPE_TAGGED_USERDATA_BASE || name_ref == 0 || name_ref > bc.strings.size())
                    return std::nullopt;
                bc.userdata_types[ud_index + LBC_TYPE_TAGGED_USERDATA_BASE - 1] = bc.str(name_ref);
                ud_index = r.read<uint8_t>();
            }
        }

        size_t nprotos = r.count(11);
        bc.protos.resize(static_cast<size_t>(nprotos));
        for (size_t i = 0; i < nprotos; ++i) {
            bc.protos[i] = parse_proto(r, bc.version, bc.type_version);
        }

        bc.main_proto = static_cast<uint32_t>(r.varint());

        if (bc.main_proto >= bc.protos.size()) return std::nullopt;

        const auto& main = bc.protos[bc.main_proto];
        bool is_roblox = !main.code.empty() && LUAU_INSN_OP(main.code[0]) != LOP_PREPVARARGS &&
            ((LUAU_INSN_OP(main.code[0]) * 203) & 0xff) == LOP_PREPVARARGS;

        for (auto& proto : bc.protos) {
            for (size_t i = 0; i < proto.code.size(); ) {
                uint32_t& insn = proto.code[i];
                uint8_t op = LUAU_INSN_OP(insn);
                if (is_roblox) op = (op * 203) & 0xff;
                if (op >= LOP__COUNT) return std::nullopt;
                size_t length = Luau::getOpLength(LuauOpcode(op));
                if (length > proto.code.size() - i) return std::nullopt;
                insn = (insn & 0xffffff00) | op;
                i += length;
            }
        }

        if (decoded) {
            decoded->assign(raw.begin() + start, raw.begin() + start + r.pos);
            for (const auto& proto : bc.protos)
                if (!proto.code.empty())
                    std::memcpy(decoded->data() + proto.code_offset, proto.code.data(), proto.code.size() * sizeof(uint32_t));
        }
        return bc;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

inline std::optional<LuauBytecode> decode_and_parse(const std::vector<uint8_t>& encrypted, std::vector<uint8_t>* decoded = nullptr) {
    if (encrypted.size() < 8) return std::nullopt;

    if (auto raw = parse_luau_bytecode(encrypted, 0, decoded)) return raw;
    if (auto raw = parse_luau_bytecode(encrypted, 8, decoded)) return raw;

    try {
        const uint8_t signature[] = {'R', 'S', 'B', '1'};
        uint8_t key[4];
        for (size_t i = 0; i < 4; ++i)
            key[i] = static_cast<uint8_t>((encrypted[i] ^ signature[i]) - i * 41);

        std::vector<uint8_t> compressed = encrypted;
        for (size_t i = 0; i < compressed.size(); ++i)
            compressed[i] ^= static_cast<uint8_t>(key[i % 4] + i * 41);

        uint32_t size;
        std::memcpy(&size, compressed.data() + 4, sizeof(size));
        if (size > 64 * 1024 * 1024) return std::nullopt;

        std::vector<uint8_t> raw(size);
        size_t result = ZSTD_decompress(raw.data(), raw.size(), compressed.data() + 8, compressed.size() - 8);
        if (ZSTD_isError(result)) return std::nullopt;
        raw.resize(result);
        return parse_luau_bytecode(raw, 0, decoded);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}
