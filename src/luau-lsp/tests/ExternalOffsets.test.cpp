#include "doctest.h"
#include "offset_cache.hpp"

TEST_CASE("external_offset_cache_rejects_invalid_values_and_builds") {
    const std::string hash(64, 'a');
    const OffsetMap offsets{{"Instance", {{"Name", 0x48}, {"Parent", 0x60}}}};
    CHECK(parse_offsets(nlohmann::json{{"Offsets", offsets}}) == offsets);
    CHECK_THROWS(parse_offsets(nlohmann::json{{"Instance", {{"Name", -1}}}}));
    CHECK_THROWS(parse_offsets(nlohmann::json{{"Instance", {{"Name", UINT64_MAX}}}}));
    CHECK_THROWS(parse_offsets(nlohmann::json::array()));
    CHECK_THROWS(offset_cache_document("../not-a-build", offsets));
    const auto file = std::filesystem::temp_directory_path() / "live-lsp-offset-cache-test.json";
    auto document = offset_cache_document(hash, offsets);
    auto write = [&] { std::ofstream output(file); output << document.dump(); };
    write();
    CHECK(read_offset_cache(file, hash) == offsets);
    CHECK(read_offset_cache(file, std::string(64, 'b')).empty());
    document["schema"] = 2;
    write();
    CHECK(read_offset_cache(file, hash).empty());
    document["schema"] = 1;
    document["architecture"] = "arm64";
    write();
    CHECK(read_offset_cache(file, hash).empty());
    { std::ofstream output(file); output << "{broken"; }
    CHECK(read_offset_cache(file, hash).empty());
    std::filesystem::remove(file);
}

#ifdef _WIN32
#include "offset_loader.hpp"
#include <array>

namespace {
struct RemoteString {
    std::array<std::uint8_t, 32> data{};
    RemoteString(const char* value) {
        auto length = static_cast<std::uint64_t>(std::strlen(value));
        if (length > 15) throw std::runtime_error("Fixture string exceeds inline storage");
        std::memcpy(data.data(), value, length);
        std::memcpy(data.data() + 16, &length, 8);
        const std::uint64_t capacity = 15;
        std::memcpy(data.data() + 24, &capacity, 8);
    }
};
struct OffsetFixture {
    std::vector<std::uint8_t> image = std::vector<std::uint8_t>(0x2000);
    std::array<std::uint8_t, 0x400> fake{}, dm{}, workspace{}, players{}, runService{};
    std::array<std::uint8_t, 0x40> dmDesc{}, workspaceDesc{}, playersDesc{}, runDesc{};
    std::array<std::uintptr_t, 6> slots{};
    std::array<std::uintptr_t, 3> children{};
    std::array<RemoteString, 4> classes{"DataModel", "Workspace", "Players", "RunService"};
    std::array<RemoteString, 3> names{"Workspace", "Players", "Run Service"};
    std::atomic<bool> stopped{false};
    Process process{static_cast<int>(GetCurrentProcessId())};

    template<class T> void put(void* address, T value) { std::memcpy(address, &value, sizeof(value)); }
    template<class T> std::uintptr_t address(T& value) { return reinterpret_cast<std::uintptr_t>(&value); }
    OffsetFixture() {
        process.base = reinterpret_cast<std::uintptr_t>(image.data());
        IMAGE_DOS_HEADER dos{};
        dos.e_magic = IMAGE_DOS_SIGNATURE;
        dos.e_lfanew = 0x80;
        put(image.data(), dos);
        IMAGE_NT_HEADERS64 nt{};
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
        nt.FileHeader.NumberOfSections = 2;
        nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
        nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt.OptionalHeader.SizeOfImage = static_cast<DWORD>(image.size());
        put(image.data() + 0x80, nt);
        IMAGE_SECTION_HEADER section{};
        section.VirtualAddress = 0x400;
        section.Misc.VirtualSize = 0x800;
        section.Characteristics = IMAGE_SCN_MEM_READ;
        put(image.data() + 0x80 + sizeof(nt), section);
        section.VirtualAddress = 0x1000;
        section.Misc.VirtualSize = 0x1000;
        section.Characteristics |= IMAGE_SCN_MEM_WRITE;
        put(image.data() + 0x80 + sizeof(nt) + sizeof(section), section);
        const char type[] = ".?AVDataModel@RBX@@";
        std::memcpy(image.data() + 0x490, type, sizeof(type));
        const std::array<std::uint32_t, 6> locator{1, 0, 0, 0x480, 0x580, 0x500};
        put(image.data() + 0x500, locator);
        put(image.data() + 0x600, process.base + 0x500);
        put(image.data() + 0x608, process.base + 0x200);
        put(image.data() + 0x1000, address(fake));
        put(fake.data(), process.base + 0x608);
        put(fake.data() + 0x120, address(dm));
        put(dm.data(), process.base + 0x608);
        put(dmDesc.data() + 0x10, address(classes[0]));
        put(dm.data() + 0x30, address(dmDesc));
        auto instances = std::array<std::uint8_t*, 3>{workspace.data(), players.data(), runService.data()};
        auto descriptors = std::array<std::uint8_t*, 3>{workspaceDesc.data(), playersDesc.data(), runDesc.data()};
        for (std::size_t i = 0; i < 3; ++i) {
            put(descriptors[i] + 0x10, address(classes[i + 1]));
            put(instances[i] + 0x30, reinterpret_cast<std::uintptr_t>(descriptors[i]));
            put(instances[i] + 0x48, address(names[i]));
            put(instances[i] + 0x60, address(dm));
            slots[i * 2] = reinterpret_cast<std::uintptr_t>(instances[i]);
        }
        children[0] = address(slots);
        children[1] = children[0] + sizeof(slots);
        children[2] = children[1];
        put(dm.data() + 0x70, address(children));
    }
};
}

TEST_CASE("external_offset_discovery_validates_relations_and_rvas") {
    OffsetFixture fixture;
    auto offsets = offset_discovery::discover(fixture.process, fixture.stopped);
    CHECK(offsets.at("FakeDataModel").at("Pointer") == 0x1000);
    CHECK(offsets.at("FakeDataModel").at("RealDataModel") == 0x120);
    CHECK(offsets.at("Instance").at("ClassDescriptor") == 0x30);
    CHECK(offsets.at("Instance").at("ClassName") == 0x10);
    CHECK(offsets.at("Instance").at("Name") == 0x48);
    CHECK(offsets.at("Instance").at("Parent") == 0x60);
    CHECK(offsets.at("Instance").at("ChildrenStart") == 0x70);
    CHECK(validate_offsets(fixture.process, offsets, fixture.stopped));
    auto stale = offsets;
    stale["Instance"]["Parent"] += 8;
    CHECK_FALSE(validate_offsets(fixture.process, stale, fixture.stopped));
    stale = offsets;
    stale["FakeDataModel"]["Pointer"] = fixture.process.base;
    CHECK_FALSE(validate_offsets(fixture.process, stale, fixture.stopped));
    fixture.put(fixture.image.data() + 0x1008, fixture.address(fixture.fake));
    CHECK(offset_discovery::discover(fixture.process, fixture.stopped) == offsets);
    OffsetFixture second;
    second.put(second.fake.data(), fixture.process.base + 0x608);
    second.put(second.dm.data(), fixture.process.base + 0x608);
    fixture.put(fixture.image.data() + 0x1008, second.address(second.fake));
    CHECK_THROWS(offset_discovery::discover(fixture.process, fixture.stopped));
    fixture.stopped = true;
    CHECK_THROWS(offset_discovery::discover(fixture.process, fixture.stopped));
    g_offsets.clear();
}
TEST_CASE("external_offset_discovery_supports_inherited_datamodel_vtables") {
    OffsetFixture fixture;
    const std::array<std::uint32_t, 6> locator{1, 0x1f0, 0, 0x480, 0x580, 0x520};
    fixture.put(fixture.image.data() + 0x520, locator);
    fixture.put(fixture.image.data() + 0x620, fixture.process.base + 0x520);
    fixture.put(fixture.image.data() + 0x628, fixture.process.base + 0x200);
    fixture.put(fixture.dm.data(), fixture.process.base + 0x628);
    auto offsets = offset_discovery::discover(fixture.process, fixture.stopped);
    CHECK(offsets.at("FakeDataModel").at("Pointer") == 0x1000);
    CHECK(offsets.at("FakeDataModel").at("RealDataModel") == 0x120);
    CHECK(validate_offsets(fixture.process, offsets, fixture.stopped));
    g_offsets.clear();
}

TEST_CASE("external_offset_discovery_supports_direct_roots_and_name_containers") {
    OffsetFixture fixture;
    fixture.put(fixture.image.data() + 0x1000, fixture.address(fixture.dm));
    fixture.names = {"CustomWorld", "GamePlayers", "GameClock"};
    std::array<std::array<std::uint8_t, 0x40>, 3> names{};
    auto instances = std::array<std::uint8_t*, 3>{fixture.workspace.data(), fixture.players.data(), fixture.runService.data()};
    for (std::size_t i = 0; i < names.size(); ++i) {
        std::memcpy(names[i].data() + 0x20, &fixture.names[i], sizeof(RemoteString));
        fixture.put(instances[i] + 0x48, fixture.address(names[i]));
    }
    auto offsets = offset_discovery::discover(fixture.process, fixture.stopped);
    CHECK(offsets.at("DataModel").at("Pointer") == 0x1000);
    CHECK(offsets.at("Instance").at("NameContainer") == 0x48);
    CHECK(offsets.at("Instance").at("Name") == 0x20);
    CHECK(validate_offsets(fixture.process, offsets, fixture.stopped));
    g_offsets.clear();
}

TEST_CASE("external_offset_loading_tries_remote_then_cache_then_discovery") {
    OffsetFixture fixture;
    const std::string hash(64, 'c');
    auto offsets = offset_discovery::discover(fixture.process, fixture.stopped);
    unsigned remoteCalls = 0, dumpCalls = 0;
    auto remote = [&](const std::string&) { ++remoteCalls; g_offsets = offsets; return true; };
    auto unavailable = [&](const std::string&) -> bool { ++remoteCalls; throw std::runtime_error("offline"); };
    auto dump = [&](const Process&, const std::atomic<bool>&) { ++dumpCalls; return offsets; };
    CHECK(load_offsets(fixture.process, "test-build", hash, fixture.stopped, remote, dump));
    CHECK(remoteCalls == 1);
    CHECK(dumpCalls == 0);
    CHECK(read_offset_cache(offset_cache_path(hash), hash) == offsets);
    CHECK(load_offsets(fixture.process, "test-build", hash, fixture.stopped, unavailable, dump));
    CHECK(remoteCalls == 2);
    CHECK(dumpCalls == 0);
    g_offsets = offsets;
    g_offsets["Instance"]["Parent"] += 8;
    save_offset_cache(hash);
    CHECK(load_offsets(fixture.process, "test-build", hash, fixture.stopped, unavailable, dump));
    CHECK(remoteCalls == 3);
    CHECK(dumpCalls == 1);
    CHECK(read_offset_cache(offset_cache_path(hash), hash) == offsets);
    std::filesystem::remove(offset_cache_path(hash));
    g_offsets.clear();
}

TEST_CASE("external_player_discovery_requires_unique_instance_references") {
    OffsetFixture fixture;
    g_offsets = offset_discovery::discover(fixture.process, fixture.stopped);
    std::array<std::uint8_t, 0x1000> player{}, players{}, workspace{}, model{};
    std::array<std::uint8_t, 0x40> playerDesc{}, modelDesc{};
    RemoteString playerClass = "Player", modelClass = "Model", playerName = "DummyPlayer";
    fixture.put(playerDesc.data() + 0x10, fixture.address(playerClass));
    fixture.put(modelDesc.data() + 0x10, fixture.address(modelClass));
    fixture.put(player.data() + 0x30, fixture.address(playerDesc));
    fixture.put(model.data() + 0x30, fixture.address(modelDesc));
    fixture.put(player.data() + 0x48, fixture.address(playerName));
    fixture.put(model.data() + 0x48, fixture.address(playerName));
    std::copy(fixture.players.begin(), fixture.players.end(), players.begin());
    std::copy(fixture.workspace.begin(), fixture.workspace.end(), workspace.begin());
    fixture.slots[0] = fixture.address(workspace);
    fixture.slots[2] = fixture.address(players);
    std::array<std::uintptr_t, 2> playerSlots{fixture.address(player), 0}, modelSlots{fixture.address(model), 0};
    std::array<std::uintptr_t, 3> playerChildren{fixture.address(playerSlots), fixture.address(playerSlots) + 16, fixture.address(playerSlots) + 16};
    std::array<std::uintptr_t, 3> modelChildren{fixture.address(modelSlots), fixture.address(modelSlots) + 16, fixture.address(modelSlots) + 16};
    fixture.put(players.data() + 0x70, fixture.address(playerChildren));
    fixture.put(workspace.data() + 0x70, fixture.address(modelChildren));
    fixture.put(players.data() + 0x130, fixture.address(player));
    fixture.put(player.data() + 0x380, fixture.address(model));
    discover_player_offsets(fixture.process, fixture.stopped);
    CHECK(g_offsets.at("Player").at("LocalPlayer") == 0x130);
    CHECK(g_offsets.at("Player").at("ModelInstance") == 0x380);
    g_offsets.erase("Player");
    fixture.put(players.data() + 0x138, fixture.address(player));
    discover_player_offsets(fixture.process, fixture.stopped);
    CHECK_FALSE(g_offsets.count("Player"));
    g_offsets.clear();
}
TEST_CASE("external_offset_fingerprint_hashes_the_complete_executable") {
    Process process{static_cast<int>(GetCurrentProcessId())};
    auto hash = process.get_exe_hash();
    CHECK(valid_offset_fingerprint(hash));
    if (auto expected = std::getenv("LIVE_LSP_TEST_EXE_SHA256")) CHECK(hash == expected);
}
#endif
