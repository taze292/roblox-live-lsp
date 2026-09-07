# Roblox Live LSP

Roblox Live LSP is a fork of [luau-lsp](https://github.com/JohnnyMorganz/luau-lsp) that adds live Roblox DataModel synchronization and executor-oriented Luau types to the VS Code extension.

This project is experimental and is not affiliated with Roblox or the upstream luau-lsp project.

## Features

- Luau diagnostics, autocomplete, navigation, and type information from luau-lsp
- Live DataModel synchronization from an executor connection
- Windows DataModel discovery through the bundled external provider
- Remote DataModel connections for split-device setups
- Additional executor and obfuscator-aware types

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

## Security

The executor provider starts a local HTTP relay. The LAN option listens on all network interfaces, so only use it on a trusted network and never expose its port to the public internet. Review executor scripts before running them.

The external provider is Windows-only and reads the Roblox process from external memory. See [its documentation](src/dm-reader/README.md) before enabling it.

## Upstream and license

The language server is derived from JohnnyMorganz's MIT-licensed luau-lsp. Upstream code and generated data remain under their respective licenses. This repository is distributed under the [MIT License](LICENSE.md).
