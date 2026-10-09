#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <bcrypt.h>
#include <filesystem>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using NtStatus = LONG;
constexpr NtStatus NT_STATUS_SUCCESS = 0;

struct CLIENT_ID_NT {
    HANDLE UniqueProcess;
    HANDLE UniqueThread;
};

struct OBJECT_ATTRIBUTES_NT {
    ULONG  Length;
    HANDLE RootDirectory;
    PVOID  ObjectName;
    ULONG  Attributes;
    PVOID  SecurityDescriptor;
    PVOID  SecurityQualityOfService;
};

using NtOpenProcessFn          = NtStatus(WINAPI*)(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES_NT*, CLIENT_ID_NT*);
using NtReadVirtualMemoryFn    = NtStatus(WINAPI*)(HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T);
using NtCloseFn                = NtStatus(WINAPI*)(HANDLE);

namespace detail {

inline std::uint32_t get_syscall_number(HMODULE ntdll, const char* name) {
    auto* addr = reinterpret_cast<unsigned char*>(GetProcAddress(ntdll, name));
    if (!addr) return 0;
    if (addr[0]==0x4c && addr[1]==0x8b && addr[2]==0xd1 && addr[3]==0xb8) {
        std::uint32_t id = 0;
        std::memcpy(&id, addr + 4, 4);
        return id;
    }
    return 0;
}

template<typename Fn>
Fn make_stub(std::uint32_t id) {
    unsigned char stub[] = {
        0x4c, 0x8b, 0xd1,
        0xb8, 0,0,0,0,
        0x0f, 0x05,
        0xc3
    };
    std::memcpy(stub + 4, &id, 4);
    void* mem = VirtualAlloc(nullptr, sizeof(stub), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) throw std::runtime_error("VirtualAlloc failed");
    std::memcpy(mem, stub, sizeof(stub));
    return reinterpret_cast<Fn>(mem);
}

struct SyscallTable {
    NtOpenProcessFn       open_process        = nullptr;
    NtReadVirtualMemoryFn read_virtual_memory = nullptr;
    NtCloseFn             close               = nullptr;
};

inline SyscallTable& syscalls() {
    static SyscallTable tbl;
    static bool init = false;
    if (init) return tbl;
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (!ntdll) throw std::runtime_error("Cannot get ntdll.dll");
    tbl.open_process        = make_stub<NtOpenProcessFn>        (get_syscall_number(ntdll, "NtOpenProcess"));
    tbl.read_virtual_memory = make_stub<NtReadVirtualMemoryFn>  (get_syscall_number(ntdll, "NtReadVirtualMemory"));
    tbl.close               = make_stub<NtCloseFn>              (get_syscall_number(ntdll, "NtClose"));
    init = true;
    return tbl;
}

}

class Process {
public:
    std::uintptr_t base = 0;

    explicit Process(int pid) {
        OBJECT_ATTRIBUTES_NT oa{};
        oa.Length = sizeof(oa);
        CLIENT_ID_NT cid{};
        cid.UniqueProcess = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(pid));
        NtStatus st = detail::syscalls().open_process(
            &handle_, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, &oa, &cid);
        if (st != NT_STATUS_SUCCESS)
            throw std::runtime_error("NtOpenProcess failed: " + std::to_string(st));
        base = module_base();
        if (!base) { detail::syscalls().close(handle_); throw std::runtime_error("module base = 0"); }
    }

    ~Process() { if (handle_) detail::syscalls().close(handle_); }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    std::string get_image_path() const {
        wchar_t pathBuf[MAX_PATH] = {0};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(handle_, 0, pathBuf, &size)) {
            char utf8Buf[MAX_PATH * 4] = {0};
            WideCharToMultiByte(CP_UTF8, 0, pathBuf, -1, utf8Buf, sizeof(utf8Buf), nullptr, nullptr);
            return std::string(utf8Buf);
        }
        return {};
    }

    bool is_alive() const {
        DWORD exitCode = 0;
        if (GetExitCodeProcess(handle_, &exitCode)) {
            return exitCode == STILL_ACTIVE;
        }
        return false;
    }

    std::string get_version_hash() const {
        std::string path = get_image_path();
        std::size_t pos = path.find("version-");
        if (pos != std::string::npos) {
            std::size_t hashStart = pos + 8;
            std::size_t len = 0;
            while (hashStart + len < path.size() && std::isxdigit(static_cast<unsigned char>(path[hashStart + len]))) {
                len++;
            }
            if (len > 0) {
                return path.substr(pos, 8 + len);
            }
        }
        return {};
    }

    std::string get_exe_hash() const {
        auto path = get_image_path();
        if (path.empty()) return {};
        std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
        if (!file) return {};
        struct HashHandles {
            BCRYPT_ALG_HANDLE algorithm = nullptr;
            BCRYPT_HASH_HANDLE hash = nullptr;
            ~HashHandles() {
                if (hash) BCryptDestroyHash(hash);
                if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
            }
        } handles;
        if (BCryptOpenAlgorithmProvider(&handles.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptCreateHash(handles.algorithm, &handles.hash, nullptr, 0, nullptr, 0, 0) < 0) return {};
        std::vector<unsigned char> buffer(64 * 1024);
        while (file) {
            file.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
            if (BCryptHashData(handles.hash, buffer.data(), static_cast<ULONG>(file.gcount()), 0) < 0) return {};
        }
        if (!file.eof()) return {};
        unsigned char digest[32];
        if (BCryptFinishHash(handles.hash, digest, sizeof(digest), 0) < 0) return {};
        std::stringstream ss;
        ss << std::hex << std::setfill('0');
        for (auto byte : digest) ss << std::setw(2) << static_cast<unsigned>(byte);
        return ss.str();
    }

    std::vector<std::uint8_t> read_bytes(std::uintptr_t addr, std::size_t size) const {
        std::vector<std::uint8_t> buf(size, 0);
        SIZE_T nread = 0;
        NtStatus st = detail::syscalls().read_virtual_memory(
            handle_, reinterpret_cast<PVOID>(addr), buf.data(), size, &nread);
        if (st != NT_STATUS_SUCCESS)
            throw std::runtime_error("NtReadVirtualMemory failed: " + std::to_string(st));
        buf.resize(nread);
        return buf;
    }

    template<typename T>
    T read(std::uintptr_t addr) const {
        T val{};
        auto buf = read_bytes(addr, sizeof(T));
        if (buf.size() == sizeof(T)) std::memcpy(&val, buf.data(), sizeof(T));
        return val;
    }

    std::uintptr_t read_ptr(std::uintptr_t addr) const { return read<std::uintptr_t>(addr); }
    std::uintptr_t read_ptr(std::uintptr_t addr, std::uintptr_t offset) const { return read_ptr(addr + offset); }

    std::string read_string(std::uintptr_t addr) const {
        int32_t len = read<int32_t>(addr + 0x10);
        if (len <= 0 || len > 1 << 20) return {};
        std::uintptr_t data = (len <= 15) ? addr : read_ptr(addr);
        if (!data) return {};
        auto raw = read_bytes(data, static_cast<std::size_t>(len));
        return { reinterpret_cast<const char*>(raw.data()), raw.size() };
    }

    std::string read_string_ptr(std::uintptr_t addr, std::uintptr_t offset) const {
        return read_string(read_ptr(addr + offset));
    }

private:
    HANDLE handle_ = nullptr;

    std::uintptr_t module_base() const {
        DWORD needed = 0;
        std::vector<HMODULE> mods(256);
        EnumProcessModulesEx(handle_, mods.data(),
            static_cast<DWORD>(mods.size() * sizeof(HMODULE)), &needed, LIST_MODULES_ALL);
        if (!needed || mods.empty() || !mods[0]) return 0;
        return reinterpret_cast<std::uintptr_t>(mods[0]);
    }
};
