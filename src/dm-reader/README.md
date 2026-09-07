# External DataModel provider

Windows-only DataModel reader that produces a `sourcemap.json` for luau-lsp, fed by live memory reads of the running Roblox process. No executor required — reads purely from external memory via raw NT syscalls (same technique as RobloxMemoryAPI).

## How it works

1. Fetches current offsets from `offsets.imtheo.lol` at startup (no hardcoded offsets).
2. Locates `RobloxPlayerBeta.exe` by process name (or `--pid` flag).
3. Opens the process via `NtOpenProcess` and walks the DataModel using the same pointer chains as RobloxMemoryAPI's Python layer.
4. Writes `sourcemap.json` whenever the tree changes. luau-lsp watches this file automatically.

## Build (Windows, MSVC/CMake)

```
cmake -B out -G "Visual Studio 17 2022" -A x64
cmake --build out --config Release
```

Output: `out/Release/external.exe` — statically linked, no runtime deps.

## Usage

```
external.exe [--out sourcemap.json] [--poll-ms 500] [--pid <pid>]
```

| Flag | Default | Description |
|---|---|---|
| `--out` | `sourcemap.json` | Output file path (luau-lsp watches this) |
| `--poll-ms` | `500` | How often to re-check the DM for changes |
| `--pid` | auto | Skip process discovery and use this PID directly |
| `--stubs` | *(off)* | Directory to write `.d.luau` stub files (future) |

## File layout

```
src/
  memory.hpp     — NT syscall wrapper (NtOpenProcess / NtReadVirtualMemory)
  offsets.hpp    — Live offset fetch from imtheo.lol + JSON parser
  instance.hpp   — RBXInstance traversal (Name, ClassName, GetChildren, bytecode)
  sourcemap.hpp  — Converts live DM tree to luau-lsp sourcemap JSON
  main.cpp       — Entry point, poll loop, auto-reconnect on Roblox restart
CMakeLists.txt
```

## What's not done yet

- **Stub generation** — `sourcemap.hpp` has a `TODO` where it should call into a bytecode parser that decrypts the script bytecode, parses the Luau proto to extract the return type shape, and writes a `.d.luau` stub alongside the sourcemap. This is intentionally left as a separate step.
- **LocalPlayer alias** — The Luau sync script injects a synthetic `LocalPlayer` node; this reader can do the same by detecting `Players.LocalPlayer` during traversal and duplicating that subtree under the name `"LocalPlayer"` just like the Luau script does. Wire it up in `sourcemap.hpp`.
