# Roblox Live LSP

Roblox Live LSP is a fork of [luau-lsp](https://github.com/JohnnyMorganz/luau-lsp) that adds live Roblox DataModel synchronization and executor-oriented Luau types to the VS Code extension.

This project is experimental and is not affiliated with Roblox or the upstream luau-lsp project.

Join the [Discord community](https://discord.gg/FJcJMuze7S) for updates and announcements.

## Features

- Luau diagnostics, autocomplete, navigation, and type information from luau-lsp
- Live DataModel synchronization from an executor connection
- Windows DataModel discovery through the bundled external provider
- Remote DataModel connections for split-device setups
- Additional executor and obfuscator-aware types

For the Zed extension, live connection bridge, and build instructions, see [the Zed guide](src/luau-lsp/editors/zed/README.md).

## Module source providers

Set `luau-lsp.bytecode.provider` to **Stub Generation** (default), **Luacid**, **lua.expert**, **Self Hosted Fission**, or **Self Hosted Shiny**. Required modules use read-only internal files; generated sources are kept in memory.

Hosted providers receive bytecode for referenced modules. Luacid supports an optional key through **Roblox Live LSP: Set Luacid API Key**. Fission and Shiny download into extension storage and run locally, or you can set `luau-lsp.bytecode.fission.endpoint` / `luau-lsp.bytecode.shiny.endpoint` to an existing decompile endpoint. Unsupported bytecode or provider failures retain the built-in stubs.

## Build

You need CMake, a C++ compiler, and Node.js 22 or newer with npm.

macOS and Linux:

```sh
./scripts/build_and_package.sh
```

Windows PowerShell, after configuring the CMake build directories:

```powershell
./scripts/build_and_package.ps1
```

The generated VSIX is written to the repository root.

## Development

Build and run the native tests from the repository root:

```sh
cmake -S src/luau-lsp -B src/luau-lsp/build -DCMAKE_BUILD_TYPE=Release
cmake --build src/luau-lsp/build --target Luau.LanguageServer.Test
(cd src/luau-lsp && build/Luau.LanguageServer.Test)
```

Check the VS Code extension:

```sh
cd src/luau-lsp/editors/code
npm ci
npm run check-types
npm run lint
```

## CI

CI runs for tags, schedules, and manually started pipelines. Commits and merge requests do not start pipelines automatically.

Windows jobs use the project runner tagged `roblox-live-lsp-windows-amd64` on protected branches and tags. Its Windows service starts automatically, runs one job at a time, and uses Git, CMake, Visual Studio 2022, Node.js, and Windows PowerShell. Linux jobs use GitLab-hosted runners; macOS jobs retain the existing optional runner.

## Security

The executor provider starts a local HTTP relay. The LAN option listens on all network interfaces, so only use it on a trusted network and never expose its port to the public internet. Review executor scripts before running them.

The external provider is built into the Windows language server and reads the Roblox process from external memory.

## Upstream and license

The language server is derived from JohnnyMorganz's MIT-licensed luau-lsp. Upstream code and generated data remain under their respective licenses. This repository is distributed under the [MIT License](LICENSE.md).
