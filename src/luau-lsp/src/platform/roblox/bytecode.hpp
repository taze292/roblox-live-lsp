// bytecode.hpp — RSB1 decrypt + zstd decompress + Luau bytecode deserializer
// Mirrors robloxmemoryapi/utils/rbx/bytecode/decryptor.py exactly for the
// RSB1 layer, then parses the raw Luau bytecode binary per the BytecodeBuilder
// serialisation format (Bytecode.h, versions 3-12).
//
// Userdata type recovery confirmed against the Decompiler reference impl:
//   - typeVersion byte is at file level (after version byte, before string table, v4+)
//   - When typeVersion == 3, a userdata map is stored between string table and proto list
//     Format: [u8 index, varint string_ref]* terminated by index == 0
//   - Type IDs 64-95 are tagged userdata; name = userdataTypes[id - 64 + 1]
//   - typeInfo blob format differs by typeVersion:
//       v1: raw function bytes directly
//       v2+: varint functionSize, varint upvalCount, varint localCount,
//            then functionBytes[functionSize], upval types, local types
//   - Function type block: byte 0x05 (function tag), byte count, count param type bytes
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <zstd.h>

namespace bc {

// ---------------------------------------------------------------------------
// Opcode constants (from Common/include/Luau/Bytecode.h — enum LuauOpcode)
// ---------------------------------------------------------------------------
constexpr uint8_t LOP_GETGLOBAL      = 7;
constexpr uint8_t LOP_SETGLOBAL      = 8;
constexpr uint8_t LOP_GETIMPORT      = 12;   // AD + AUX
constexpr uint8_t LOP_GETTABLE       = 13;
constexpr uint8_t LOP_SETTABLE       = 14;   // ABC: A=table_reg, B=key_reg, C=val_reg
constexpr uint8_t LOP_GETTABLEKS     = 15;   // ABC + AUX
constexpr uint8_t LOP_SETTABLEKS     = 16;   // ABC + AUX: A=table_reg, B=val_reg, C=slot; AUX=const_idx (string key)
constexpr uint8_t LOP_GETTABLEN      = 17;
constexpr uint8_t LOP_SETTABLEN      = 18;
constexpr uint8_t LOP_NEWCLOSURE     = 19;   // AD: A=dst_reg, D=child_proto_local_idx; followed by CAPTURE insns
constexpr uint8_t LOP_NAMECALL       = 20;   // ABC + AUX
constexpr uint8_t LOP_CALL           = 21;
constexpr uint8_t LOP_RETURN         = 22;
constexpr uint8_t LOP_JUMPIFEQ       = 27;
constexpr uint8_t LOP_JUMPIFLE       = 28;
constexpr uint8_t LOP_JUMPIFLT       = 29;
constexpr uint8_t LOP_JUMPIFNOTEQ    = 30;
constexpr uint8_t LOP_JUMPIFNOTLE    = 31;
constexpr uint8_t LOP_JUMPIFNOTLT    = 32;
constexpr uint8_t LOP_NEWTABLE       = 53;   // ABC + AUX
constexpr uint8_t LOP_DUPTABLE       = 54;   // AD
constexpr uint8_t LOP_SETLIST        = 55;   // ABC + AUX
constexpr uint8_t LOP_FORGLOOP       = 58;
constexpr uint8_t LOP_DUPCLOSURE     = 64;   // AD: A=dst_reg, D=const_idx (Closure constant)
constexpr uint8_t LOP_LOADKX         = 66;   // AD + AUX
constexpr uint8_t LOP_JUMPX          = 67;
constexpr uint8_t LOP_FASTCALL       = 68;
constexpr uint8_t LOP_COVERAGE       = 69;
constexpr uint8_t LOP_CAPTURE        = 70;
constexpr uint8_t LOP_SUBRK          = 71;
constexpr uint8_t LOP_DIVRK          = 72;
constexpr uint8_t LOP_FASTCALL1      = 73;
constexpr uint8_t LOP_FASTCALL2      = 74;
constexpr uint8_t LOP_FASTCALL2K     = 75;   // + AUX
constexpr uint8_t LOP_FORGPREP       = 76;
constexpr uint8_t LOP_JUMPXEQKNIL    = 77;   // + AUX
constexpr uint8_t LOP_JUMPXEQKB      = 78;   // + AUX
constexpr uint8_t LOP_JUMPXEQKN      = 79;   // + AUX
constexpr uint8_t LOP_JUMPXEQKS      = 80;   // + AUX
constexpr uint8_t LOP_IDIV           = 81;
constexpr uint8_t LOP_IDIVK          = 82;
constexpr uint8_t LOP_GETUDATAKS     = 83;
constexpr uint8_t LOP_SETUDATAKS     = 84;
constexpr uint8_t LOP_NAMECALLUDATA  = 85;
constexpr uint8_t LOP_NEWCLASSMEMBER = 86;
constexpr uint8_t LOP_FASTCALL3      = 60;   // + AUX
constexpr uint8_t LOP_CMPPROTO       = 88;   // AD + AUX
constexpr uint8_t LOP_CALLFB         = 87;   // ABC + AUX

// LuauBytecodeType values
constexpr uint8_t LBC_TYPE_NIL              = 0;
constexpr uint8_t LBC_TYPE_BOOLEAN          = 1;
constexpr uint8_t LBC_TYPE_NUMBER           = 2;
constexpr uint8_t LBC_TYPE_STRING           = 3;
constexpr uint8_t LBC_TYPE_TABLE            = 4;
constexpr uint8_t LBC_TYPE_FUNCTION         = 5;
constexpr uint8_t LBC_TYPE_THREAD           = 6;
constexpr uint8_t LBC_TYPE_USERDATA         = 7;
constexpr uint8_t LBC_TYPE_VECTOR           = 8;
constexpr uint8_t LBC_TYPE_BUFFER           = 9;
constexpr uint8_t LBC_TYPE_INTEGER          = 10;
constexpr uint8_t LBC_TYPE_ANY              = 15;
constexpr uint8_t LBC_TYPE_TAGGED_USERDATA_BASE = 64;
constexpr uint8_t LBC_TYPE_TAGGED_USERDATA_END  = 96;
constexpr uint8_t LBC_TYPE_OPTIONAL_BIT    = 0x80;

// Function type block tag
constexpr uint8_t LBC_FUNCTYPE_TAG         = 5;

// LBC_CONSTANT tags
constexpr uint8_t LBC_CONSTANT_NIL                  = 0;
constexpr uint8_t LBC_CONSTANT_BOOLEAN              = 1;
constexpr uint8_t LBC_CONSTANT_NUMBER               = 2;
constexpr uint8_t LBC_CONSTANT_STRING               = 3;
constexpr uint8_t LBC_CONSTANT_IMPORT               = 4;
constexpr uint8_t LBC_CONSTANT_TABLE                = 5;
constexpr uint8_t LBC_CONSTANT_CLOSURE              = 6;
constexpr uint8_t LBC_CONSTANT_VECTOR               = 7;
constexpr uint8_t LBC_CONSTANT_TABLE_WITH_CONSTANTS = 8;
constexpr uint8_t LBC_CONSTANT_INTEGER              = 9;
constexpr uint8_t LBC_CONSTANT_CLASS_SHAPE          = 10;

// ---------------------------------------------------------------------------
// Opcodes that require one mandatory AUX word following the main word
// ---------------------------------------------------------------------------
inline bool has_aux(uint8_t op) {
    switch (op) {
        case LOP_GETGLOBAL:
        case LOP_SETGLOBAL:
        case LOP_GETIMPORT:
        case LOP_GETTABLEKS:
        case LOP_SETTABLEKS:
        case LOP_NAMECALL:
        case LOP_JUMPIFEQ:
        case LOP_JUMPIFLE:
        case LOP_JUMPIFLT:
        case LOP_JUMPIFNOTEQ:
        case LOP_JUMPIFNOTLE:
        case LOP_JUMPIFNOTLT:
        case LOP_NEWTABLE:
        case LOP_SETLIST:
        case LOP_FORGLOOP:
        case LOP_FASTCALL3:
        case LOP_LOADKX:
        case LOP_FASTCALL2:
        case LOP_FASTCALL2K:
        case LOP_JUMPXEQKNIL:
        case LOP_JUMPXEQKB:
        case LOP_JUMPXEQKN:
        case LOP_JUMPXEQKS:
        case LOP_GETUDATAKS:
        case LOP_SETUDATAKS:
        case LOP_NAMECALLUDATA:
        case LOP_NEWCLASSMEMBER:
        case LOP_CALLFB:
        case LOP_CMPPROTO:
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------------------------
// Constant value (per-proto pool)
// ---------------------------------------------------------------------------
struct Constant {
    enum class Kind { Nil, Boolean, Number, String, Import, Closure, Other };
    Kind     kind        = Kind::Nil;
    bool     boolean     = false;
    double   number      = 0.0;
    uint32_t string_idx  = 0;   // 1-based index into global string table
    uint32_t closure_idx = 0;   // index into flat proto list
    uint32_t import_id   = 0;
};

// ---------------------------------------------------------------------------
// Decoded function type signature (from typeInfo blob)
// ---------------------------------------------------------------------------
struct FuncTypeInfo {
    std::vector<uint8_t> param_types;  // one per param (raw LuauBytecodeType byte)
};

// ---------------------------------------------------------------------------
// Function prototype
// ---------------------------------------------------------------------------
struct Proto {
    uint8_t maxstacksize = 0;
    uint8_t numparams    = 0;
    uint8_t nups         = 0;
    uint8_t isvararg     = 0;
    uint8_t flags        = 0;

    // Decoded from typeInfo blob; nullopt if no type info present
    std::optional<FuncTypeInfo> func_types;

    std::vector<uint32_t> code;      // raw 32-bit instruction words
    std::vector<Constant> constants;
    std::vector<uint32_t> child_ids; // indices into flat proto list

    uint32_t    linedefined   = 0;
    uint32_t    debugname_idx = 0;   // 1-based index into global string table
    std::string debugname;           // resolved from string table
};

// ---------------------------------------------------------------------------
// Parsed Luau bytecode blob
// ---------------------------------------------------------------------------
struct LuauBytecode {
    uint8_t version      = 0;
    uint8_t type_version = 0;  // separate type encoding version (v4+)

    std::vector<std::string> strings;  // 0-indexed; str(k) = strings[k-1]

    // Userdata type map: key = type_id (64-95), value = type name string
    // Only populated when type_version == 3
    std::unordered_map<uint8_t, std::string> userdata_types;

    std::vector<Proto> protos;
    uint32_t           main_proto = 0;

    const std::string& str(uint32_t idx) const {
        static const std::string empty;
        if (idx == 0 || idx > static_cast<uint32_t>(strings.size())) return empty;
        return strings[idx - 1];
    }

    // Resolve a type byte to a human-readable name using the userdata map
    std::string type_name(uint8_t t) const;
};

// ---------------------------------------------------------------------------
// Byte reader — safe cursor over a byte buffer
// ---------------------------------------------------------------------------
struct Reader {
    const uint8_t* data;
    size_t         size;
    size_t         pos = 0;

    bool can_read(size_t n) const { return pos + n <= size; }

    uint8_t u8() {
        if (!can_read(1)) throw std::runtime_error("bytecode truncated (u8)");
        return data[pos++];
    }

    int32_t i32() {
        if (!can_read(4)) throw std::runtime_error("bytecode truncated (i32)");
        int32_t v;
        std::memcpy(&v, data + pos, 4);
        pos += 4;
        return v;
    }

    uint32_t u32() {
        if (!can_read(4)) throw std::runtime_error("bytecode truncated (u32)");
        uint32_t v;
        std::memcpy(&v, data + pos, 4);
        pos += 4;
        return v;
    }

    double f64() {
        if (!can_read(8)) throw std::runtime_error("bytecode truncated (f64)");
        double v;
        std::memcpy(&v, data + pos, 8);
        pos += 8;
        return v;
    }

    float f32() {
        if (!can_read(4)) throw std::runtime_error("bytecode truncated (f32)");
        float v;
        std::memcpy(&v, data + pos, 4);
        pos += 4;
        return v;
    }

    uint64_t varint() {
        uint64_t result = 0;
        int shift = 0;
        while (true) {
            uint8_t b = u8();
            result |= static_cast<uint64_t>(b & 0x7F) << shift;
            if (!(b & 0x80)) break;
            shift += 7;
        }
        return result;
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

// ---------------------------------------------------------------------------
// LuauBytecode::type_name implementation (needs full struct def)
// ---------------------------------------------------------------------------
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
        case LBC_TYPE_INTEGER:  name = "number";           break;
        case LBC_TYPE_ANY:      name = "any";              break;
        default:
            // Tagged userdata: IDs 64-95
            if (base >= LBC_TYPE_TAGGED_USERDATA_BASE &&
                base <  LBC_TYPE_TAGGED_USERDATA_END) {
                auto it = userdata_types.find(base);
                if (it != userdata_types.end() && !it->second.empty()) {
                    name = it->second;  // e.g. "Instance", "BasePart"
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

// ---------------------------------------------------------------------------
// Parse the typeInfo blob for one proto and extract function parameter types.
//
// Reference: Decompiler/src/utils/shared/Types.luau :: parseFunctionTypes
//
// typeVersion == 1 (file-level):
//   typeInfo blob = raw function bytes directly
//
// typeVersion >= 2:
//   varint functionSize
//   varint upvalCount
//   varint localCount
//   bytes[functionSize]  ← the function bytes
//   u8[upvalCount]       ← upvalue types
//   { u8 type, u8 reg, varint startpc, varint length }[localCount] ← local types
//
// Function bytes format (encodedType must be 0x05):
//   u8 encodedType  (== 5 for a function)
//   u8 count        (number of params including return type? no — just params)
//   u8[count]       param type bytes
// ---------------------------------------------------------------------------
inline std::optional<FuncTypeInfo> parse_typeinfo_blob(
    const std::string& raw, uint8_t file_type_version)
{
    if (raw.empty()) return std::nullopt;

    const uint8_t* data = reinterpret_cast<const uint8_t*>(raw.data());
    size_t size = raw.size();

    // Determine which bytes are the function type block
    std::string func_bytes;

    if (file_type_version <= 1) {
        // v1: the entire blob IS the function bytes
        func_bytes = raw;
    } else {
        // v2+: outer wrapper first
        Reader r{data, size};
        uint64_t func_size   = r.varint();
        uint64_t upval_count = r.varint();
        uint64_t local_count = r.varint();

        func_bytes = (func_size > 0) ? r.read_bytes(static_cast<size_t>(func_size))
                                     : std::string{};
        // skip upvalue types
        r.skip(static_cast<size_t>(upval_count));
        // skip local types (each: u8 + u8 + varint + varint)
        for (uint64_t i = 0; i < local_count; ++i) {
            r.u8(); r.u8(); r.varint(); r.varint();
        }
    }

    if (func_bytes.size() < 2) return std::nullopt;

    // Function bytes: byte0 = type tag (must be 5), byte1 = param count, byte2+ = types
    uint8_t tag   = static_cast<uint8_t>(func_bytes[0]);
    if (tag != LBC_FUNCTYPE_TAG) return std::nullopt;

    uint8_t count = static_cast<uint8_t>(func_bytes[1]);
    FuncTypeInfo fti;
    for (uint8_t i = 0; i < count && (i + 2) < func_bytes.size(); ++i)
        fti.param_types.push_back(static_cast<uint8_t>(func_bytes[i + 2]));

    return fti;
}

// ---------------------------------------------------------------------------
// Parse one proto from the reader
// ---------------------------------------------------------------------------
inline Proto parse_proto(Reader& r, uint8_t bc_version, uint8_t type_version) {
    Proto p;
    p.maxstacksize = r.u8();
    p.numparams    = r.u8();
    p.nups         = r.u8();
    p.isvararg     = r.u8();

    if (bc_version >= 4) {
        p.flags = r.u8();

        uint64_t ti_size = r.varint();
        if (ti_size > 0) {
            std::string ti_raw = r.read_bytes(static_cast<size_t>(ti_size));
            p.func_types = parse_typeinfo_blob(ti_raw, type_version);
        }
    }

    // Instructions
    uint64_t sizecode = r.varint();
    p.code.resize(static_cast<size_t>(sizecode));
    for (size_t i = 0; i < sizecode; ++i)
        p.code[i] = r.u32();

    // Constants
    uint64_t sizek = r.varint();
    p.constants.resize(static_cast<size_t>(sizek));
    for (size_t i = 0; i < sizek; ++i) {
        uint8_t tag = r.u8();
        Constant& c = p.constants[i];
        switch (tag) {
            case LBC_CONSTANT_NIL:
                c.kind = Constant::Kind::Nil;
                break;
            case LBC_CONSTANT_BOOLEAN:
                c.kind    = Constant::Kind::Boolean;
                c.boolean = r.u8() != 0;
                break;
            case LBC_CONSTANT_NUMBER:
                c.kind   = Constant::Kind::Number;
                c.number = r.f64();
                break;
            case LBC_CONSTANT_STRING:
                c.kind       = Constant::Kind::String;
                c.string_idx = static_cast<uint32_t>(r.varint());
                break;
            case LBC_CONSTANT_IMPORT:
                c.kind      = Constant::Kind::Import;
                c.import_id = r.u32();
                break;
            case LBC_CONSTANT_TABLE: {
                c.kind = Constant::Kind::Other;
                uint64_t nkeys = r.varint();
                for (uint64_t k = 0; k < nkeys; ++k) r.varint();
                break;
            }
            case LBC_CONSTANT_CLOSURE:
                c.kind        = Constant::Kind::Closure;
                c.closure_idx = static_cast<uint32_t>(r.varint());
                break;
            case LBC_CONSTANT_VECTOR:
                c.kind = Constant::Kind::Other;
                r.skip(16); // 4 × float32
                break;
            case LBC_CONSTANT_TABLE_WITH_CONSTANTS: {
                c.kind = Constant::Kind::Other;
                uint64_t nkeys = r.varint();
                for (uint64_t k = 0; k < nkeys; ++k) {
                    r.varint(); // key string index
                    r.i32();    // value constant (signed int32 per Decompiler source)
                }
                break;
            }
            case LBC_CONSTANT_INTEGER:
                // Decompiler reads: u8 negative + varint64 magnitude
                // But BytecodeBuilder writes a plain int32. Use u8+varint to be safe.
                c.kind = Constant::Kind::Other;
                { bool neg = r.u8() != 0; (void)neg; r.varint(); }
                break;
            case LBC_CONSTANT_CLASS_SHAPE: {
                c.kind = Constant::Kind::Other;
                r.varint(); // className string index
                uint64_t propCount   = r.varint();
                uint64_t methodCount = r.varint();
                for (uint64_t k = 0; k < propCount;   ++k) r.varint();
                for (uint64_t k = 0; k < methodCount; ++k) r.varint();
                break;
            }
            default:
                throw std::runtime_error("Unknown constant tag: " + std::to_string(tag));
        }
    }

    // Child proto references
    uint64_t sizep = r.varint();
    p.child_ids.resize(static_cast<size_t>(sizep));
    for (size_t i = 0; i < sizep; ++i)
        p.child_ids[i] = static_cast<uint32_t>(r.varint());

    p.linedefined   = static_cast<uint32_t>(r.varint());
    p.debugname_idx = static_cast<uint32_t>(r.varint());

    // Line info block (byte flag, then data if enabled)
    if (r.u8() != 0) {
        uint8_t linegaplog2 = r.u8();
        size_t  sz          = p.code.size();
        r.skip(sz); // per-instruction line deltas
        size_t abs_count = (sz == 0) ? 0 : ((sz - 1) >> linegaplog2) + 1;
        r.skip(abs_count * 4); // absolute line uint32s
    }

    // Debug info block (byte flag, then locals + upvals if enabled)
    if (r.u8() != 0) {
        uint64_t sizel = r.varint();
        for (uint64_t i = 0; i < sizel; ++i) {
            r.varint(); // varname string index
            r.varint(); // startpc
            r.varint(); // endpc
            r.u8();     // reg
        }
        uint64_t sizeupvals = r.varint();
        for (uint64_t i = 0; i < sizeupvals; ++i)
            r.varint(); // upvalue name string index
    }

    // Feedback slots (v11+)
    if (bc_version >= 11) {
        uint64_t fb_count = r.varint();
        for (uint64_t i = 0; i < fb_count; ++i) {
            r.u8();     // kind
            r.varint(); // pc
        }
    }

    return p;
}

// ---------------------------------------------------------------------------
// RSB1 decryption — mirrors decrypt_rsb1 in decryptor.py exactly
// ---------------------------------------------------------------------------
inline std::vector<uint8_t> decrypt_rsb1(const std::vector<uint8_t>& enc) {
    if (enc.size() < 8) throw std::runtime_error("RSB1 data too short");

    static const uint8_t hdr[4] = {'R','S','B','1'};
    uint8_t key[4];
    for (int i = 0; i < 4; ++i) {
        uint8_t offset_term = static_cast<uint8_t>((i * 41) % 256);
        key[i] = static_cast<uint8_t>((hdr[i] ^ enc[i]) - offset_term + 256) % 256;
    }

    std::vector<uint8_t> dec(enc.size());
    for (size_t i = 0; i < enc.size(); ++i)
        dec[i] = enc[i] ^ static_cast<uint8_t>((key[i % 4] + i * 41) % 256);

    if (dec[0]!='R'||dec[1]!='S'||dec[2]!='B'||dec[3]!='1')
        throw std::runtime_error("RSB1 decryption: header mismatch");

    return dec;
}

// ---------------------------------------------------------------------------
// RSB1 payload decompression → raw Luau bytecode bytes
// ---------------------------------------------------------------------------
inline std::vector<uint8_t> decompress_rsb1(const std::vector<uint8_t>& dec) {
    if (dec.size() < 8) throw std::runtime_error("RSB1 payload too short");

    uint32_t uncompressed_size;
    std::memcpy(&uncompressed_size, dec.data() + 4, 4);

    if (uncompressed_size > 64 * 1024 * 1024)
        throw std::runtime_error("RSB1 decompressed size too large");

    std::vector<uint8_t> out(uncompressed_size);
    size_t result = ZSTD_decompress(out.data(), out.size(),
                                    dec.data() + 8, dec.size() - 8);
    if (ZSTD_isError(result))
        throw std::runtime_error(std::string("zstd: ") + ZSTD_getErrorName(result));

    out.resize(result);
    return out;
}

// ---------------------------------------------------------------------------
// Full parse pipeline: raw Luau bytecode bytes → LuauBytecode
// ---------------------------------------------------------------------------
inline std::optional<LuauBytecode> parse_luau_bytecode(const std::vector<uint8_t>& raw) {
    if (raw.empty()) return std::nullopt;

    Reader r{raw.data(), raw.size()};
    LuauBytecode bc;

    bc.version = r.u8();
    if (bc.version == 0) return std::nullopt; // compile error
    if (bc.version < 3 || bc.version > 12)   return std::nullopt;

    // Global type version byte (v4+) — comes BEFORE the string table
    if (bc.version >= 4)
        bc.type_version = r.u8();

    // Global string table
    uint64_t nstrings = r.varint();
    bc.strings.resize(static_cast<size_t>(nstrings));
    for (size_t i = 0; i < nstrings; ++i)
        bc.strings[i] = r.sized_string();

    // Userdata type map (type_version == 3 only, stored between string table and protos)
    // Format: while (u8 index != 0) { u8 index, varint string_ref }
    // Reference: Parser.luau lines 393-401
    if (bc.type_version == 3) {
        uint8_t ud_index = r.u8();
        while (ud_index != 0) {
            uint32_t name_ref = static_cast<uint32_t>(r.varint());
            bc.userdata_types[ud_index + 63] = bc.str(name_ref);
            ud_index = r.u8();
        }
    }

    // Flat proto list
    uint64_t nprotos = r.varint();
    bc.protos.resize(static_cast<size_t>(nprotos));
    for (size_t i = 0; i < nprotos; ++i) {
        bc.protos[i] = parse_proto(r, bc.version, bc.type_version);
        bc.protos[i].debugname = bc.str(bc.protos[i].debugname_idx);
    }

    bc.main_proto = static_cast<uint32_t>(r.varint());

    // Auto-detect Roblox scrambled bytecode and descramble in-place
    bool is_roblox = false;
    if (bc.main_proto < bc.protos.size()) {
        const auto& main = bc.protos[bc.main_proto];
        if (!main.code.empty()) {
            uint8_t wire_op = main.code[0] & 0xFF;
            if (wire_op == 65) {
                is_roblox = false;
            } else if (((wire_op * 203) & 0xFF) == 65) {
                is_roblox = true;
            }
        }
    }

    if (is_roblox) {
        for (auto& proto : bc.protos) {
            for (size_t i = 0; i < proto.code.size(); ) {
                uint32_t& insn = proto.code[i];
                uint8_t wire_op = insn & 0xFF;
                uint8_t real_op = (wire_op * 203) & 0xFF;
                insn = (insn & 0xFFFFFF00) | real_op;
                i += (has_aux(real_op) ? 2 : 1);
            }
        }
    }

    return bc;
}

// ---------------------------------------------------------------------------
// Decode raw bytes from memory (encrypted) → raw Luau bytecode bytes
// ---------------------------------------------------------------------------
inline std::optional<std::vector<uint8_t>> decode_bytecode(const std::vector<uint8_t>& encrypted) {
    try {
        auto dec = decrypt_rsb1(encrypted);
        return decompress_rsb1(dec);
    } catch (...) {
        return std::nullopt;
    }
}

// ---------------------------------------------------------------------------
// Convenience: decrypt RSB1 + decompress + parse
// ---------------------------------------------------------------------------
inline std::optional<LuauBytecode> decode_and_parse(const std::vector<uint8_t>& encrypted) {
    try {
        auto dec = decrypt_rsb1(encrypted);
        auto raw = decompress_rsb1(dec);
        return parse_luau_bytecode(raw);
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace bc
