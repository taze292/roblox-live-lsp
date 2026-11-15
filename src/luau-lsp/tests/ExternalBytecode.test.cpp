#include "doctest.h"
#include "ScopedFlags.h"
#include "Luau/Compiler.h"
#include "LuauFileUtils.hpp"
#include "stub_gen.hpp"
#ifdef _WIN32
#include "instance.hpp"
#include <array>
#endif

LUAU_FASTFLAG(LuauEmitCallFeedback)

namespace {

std::string encodeOpcodes(std::string raw) {
    auto canonical = bc::parse_luau_bytecode({raw.begin(), raw.end()});
    REQUIRE(canonical);
    for (auto& proto : canonical->protos) {
        for (size_t i = 0; i < proto.code.size(); ) {
            uint8_t op = LUAU_INSN_OP(proto.code[i]);
            raw[proto.code_offset + i * sizeof(uint32_t)] = static_cast<char>(op * 227);
            i += Luau::getOpLength(LuauOpcode(op));
        }
    }
    return raw;
}

std::vector<uint8_t> encrypt(const std::string& raw) {
    std::vector<uint8_t> result(8 + ZSTD_compressBound(raw.size()));
    std::memcpy(result.data(), "RSB1", 4);
    uint32_t size = static_cast<uint32_t>(raw.size());
    std::memcpy(result.data() + 4, &size, 4);
    size_t compressed = ZSTD_compress(result.data() + 8, result.size() - 8, raw.data(), raw.size(), 1);
    REQUIRE_FALSE(ZSTD_isError(compressed));
    result.resize(8 + compressed);
    const uint8_t key[] = {0x12, 0x34, 0x56, 0x78};
    for (size_t i = 0; i < result.size(); ++i)
        result[i] ^= static_cast<uint8_t>(key[i % 4] + i * 41);
    return result;
}

}

TEST_CASE("external_bytecode_uses_bundled_luau") {
    ScopedFastFlag feedback{FFlag::LuauEmitCallFeedback, true};
    const char* userdataTypes[] = {"Instance", nullptr};
    Luau::CompileOptions options;
    options.typeInfoLevel = 1;
    options.debugLevel = 2;
    options.userdataTypes = userdataTypes;
    options.vectorPrecision = 1;
    const std::string source = R"(
local function delayed(value: number) return value end
pcall(print, "check")
local module = {}
local captured = ...
function module.add(a: number, b: number)
    return a + b
end
function module.use(value: Instance, ...)
    return captured, value, ...
end
module.vector = vector.create(1, 2, 3)
module.delayed = delayed
return module
)";

    for (int version : {9, 11, 12, 13, static_cast<int>(LBC_VERSION_TARGET)}) {
        CAPTURE(version);
        // Luau 0.741 compiled the legacy fixtures from the source above.
        auto canonical = version == LBC_VERSION_TARGET ? std::optional{Luau::compile(source, options)}
                                                       : Luau::FileUtils::readFile("tests/testdata/external-bytecode-v" + std::to_string(version) + ".bin");
        REQUIRE(canonical);
        REQUIRE_FALSE(canonical->empty());
        REQUIRE(static_cast<uint8_t>((*canonical)[0]) == version);
        const auto encoded = encodeOpcodes(*canonical);
        for (bool scrambled : {false, true}) {
            CAPTURE(scrambled);
            const auto& raw = scrambled ? encoded : *canonical;
            std::vector<uint8_t> decoded;
            auto parsed = bc::decode_and_parse(encrypt(raw), &decoded);
            CHECK(std::string(decoded.begin(), decoded.end()) == *canonical);
            REQUIRE(parsed.has_value());
            bool hasFastPcall = false;
            const auto& code = parsed->protos[parsed->main_proto].code;
            for (size_t pc = 0; pc < code.size(); pc += Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(code[pc]))))
                hasFastPcall |= LUAU_INSN_OP(code[pc]) == LOP_FASTPCALL;
            CHECK(hasFastPcall == (version >= 14));
            std::vector<uint8_t> providerBytes;
            CHECK_FALSE(stub::process_module_script(encrypt(raw), "Module", &providerBytes).empty());
            CHECK(std::string(providerBytes.begin(), providerBytes.end()) == encoded);
            auto exports = stub::extract_exports(*parsed);
            REQUIRE(exports.size() == 3);
            CHECK(exports[0].name == "add");
            CHECK(exports[0].param_types == std::vector<std::string>{"number", "number"});
            CHECK(exports[1].name == "use");
            CHECK(exports[1].param_types == std::vector<std::string>{"Instance"});
            CHECK(exports[1].isvararg == 1);
            CHECK(exports[2].name == "delayed");
            CHECK(exports[2].param_types == std::vector<std::string>{"number"});
            auto stub = stub::generate_stub("Module", exports);
            CHECK(stub.find("function module.add(arg1: number, arg2: number) end") != std::string::npos);
            CHECK(stub.find("function module.use(arg1: Instance, ...: any) end") != std::string::npos);
            CHECK(stub.find("function module.delayed(arg1: number) end") != std::string::npos);
            CHECK(Luau::compile(stub)[0] != 0);
            auto withTrailer = bc::decode_and_parse(encrypt(raw + std::string(24, '\xff')), &decoded);
            CHECK(std::string(decoded.begin(), decoded.end()) == *canonical);
            REQUIRE(withTrailer.has_value());
            CHECK(withTrailer->protos[withTrailer->main_proto].code == parsed->protos[parsed->main_proto].code);
            auto trailerExports = stub::extract_exports(*withTrailer);
            REQUIRE(trailerExports.size() == exports.size());
            CHECK(trailerExports[0].name == "add");
            CHECK(trailerExports[1].name == "use");
            std::string coreBytes = std::string(8, '\x93') + raw;
            auto core = bc::decode_and_parse({coreBytes.begin(), coreBytes.end()}, &decoded);
            CHECK(std::string(decoded.begin(), decoded.end()) == *canonical);
            REQUIRE(core.has_value());
            CHECK(core->protos[core->main_proto].code == parsed->protos[parsed->main_proto].code);
            for (size_t end = 0; end < raw.size(); ++end) {
                std::vector<uint8_t> truncated(raw.begin(), raw.begin() + end);
                REQUIRE_FALSE(bc::parse_luau_bytecode(truncated).has_value());
            }
        }
    }

    CHECK_FALSE(bc::parse_luau_bytecode({LBC_VERSION_TARGET, LBC_TYPE_VERSION_TARGET, 0xff, 0xff, 0xff, 0xff, 0x7f}));
    CHECK_FALSE(bc::decode_and_parse({1, 2, 3}));
    CHECK(stub::base64_encode({}) == "");
    CHECK(stub::base64_encode({102}) == "Zg==");
    CHECK(stub::base64_encode({102, 111}) == "Zm8=");
    CHECK(stub::base64_encode({102, 111, 111}) == "Zm9v");
    CHECK_FALSE(bc::decode_and_parse(encrypt("broken")));
    CHECK_FALSE(bc::parse_luau_bytecode({7, 3}, 8));
    CHECK_FALSE(bc::decode_and_parse(std::vector<uint8_t>(8, 0x93)));
    CHECK(stub::process_module_script(encrypt("broken"), "Module").empty());
}

TEST_CASE("external_bytecode_tracks_exports_across_register_reads") {
    for (auto op : {LOP_CMPPROTO, LOP_JUMPIFNOT, LOP_JUMPXEQKNIL, LOP_JUMPXEQKB, LOP_JUMPXEQKN, LOP_JUMPXEQKS,
             LOP_LOADNIL, LOP_CALL, LOP_CALLFB, LOP_NEWCLASS}) {
        CAPTURE(op);
        bc::LuauBytecode bytecode;
        bytecode.strings = {"example"};
        bytecode.protos.resize(2);
        auto& main = bytecode.protos[0];
        main.child_ids = {1};
        main.constants = {{LBC_CONSTANT_STRING, 1}};
        main.code = {LOP_NEWCLOSURE, uint32_t(op)};
        if (Luau::getOpLength(op) == 2)
            main.code.push_back(0);
        main.code.insert(main.code.end(), {LOP_SETTABLEKS | (1u << 16), 0});
        bytecode.protos[1].numparams = 1;
        bytecode.protos[1].param_types = std::vector<uint8_t>{LBC_TYPE_NUMBER};

        auto exports = stub::extract_exports(bytecode);
        if (op == LOP_LOADNIL || op == LOP_CALL || op == LOP_CALLFB || op == LOP_NEWCLASS) {
            CHECK(exports.empty());
        } else {
            REQUIRE(exports.size() == 1);
            CHECK(exports[0].name == "example");
            CHECK(exports[0].param_types == std::vector<std::string>{"number"});
        }
    }
}

#ifdef _WIN32
TEST_CASE("external_bytecode_layout_requires_two_modules_and_a_unique_match") {
    std::string raw = encodeOpcodes(Luau::compile("return {value = 1}"));
    std::string core = std::string(8, '\x93') + raw;
    auto game = encrypt(raw);
    std::array<std::uintptr_t, 0x200 / sizeof(std::uintptr_t)> coreModule{}, gameModule{};
    std::array<std::uintptr_t, 0x60 / sizeof(std::uintptr_t)> coreStorage{}, gameStorage{};
    coreStorage[0x18 / 8] = reinterpret_cast<std::uintptr_t>(core.data());
    coreStorage[0x28 / 8] = core.size();
    gameStorage[0x18 / 8] = reinterpret_cast<std::uintptr_t>(game.data());
    gameStorage[0x28 / 8] = game.size();
    coreModule[0x138 / 8] = reinterpret_cast<std::uintptr_t>(coreStorage.data());
    gameModule[0x138 / 8] = reinterpret_cast<std::uintptr_t>(gameStorage.data());
    Process proc(GetCurrentProcessId());
    RBXInstance first{reinterpret_cast<std::uintptr_t>(coreModule.data()), &proc};
    RBXInstance second{reinterpret_cast<std::uintptr_t>(gameModule.data()), &proc};
    auto layout = find_module_bytecode_layout(first, second);
    REQUIRE(layout);
    CHECK(layout->first == 0x138);
    CHECK(layout->second == 0x18);

    gameStorage[0x28 / 8] = game.size() - 1;
    CHECK_FALSE(find_module_bytecode_layout(first, second));
    gameStorage[0x28 / 8] = game.size();
    coreModule[0x140 / 8] = coreModule[0x138 / 8];
    gameModule[0x140 / 8] = gameModule[0x138 / 8];
    CHECK_FALSE(find_module_bytecode_layout(first, second));
}
#endif
