# Roblox Live LSP for Zed

A Zed extension based on [4teapo/zed-luau](https://github.com/4teapo/zed-luau). The original grammar, queries, completion labels, and configuration adapter are reused; see [.upstream-commit](.upstream-commit) and [LICENSE](LICENSE).

The extension launches our native language server through a Node bridge. Executor synchronization, lazy hierarchy expansion, remote HTTP types, and all five module-source providers reuse the VS Code implementation. Windows external attachment and remote relay connections are also available.

## Build and install

Requires Node.js 22+, npm, Rust with `wasm32-wasip1`, CMake, and a C++ compiler. From the repository root:

```sh
npm ci --prefix src/luau-lsp/editors/code
cmake -S src/luau-lsp -B build/zed -DCMAKE_BUILD_TYPE=Release
cmake --build build/zed --target Luau.LanguageServer.CLI --config Release
node src/luau-lsp/editors/zed/build.mjs build/zed/luau-lsp
rustup target add wasm32-wasip1
cargo build --manifest-path src/luau-lsp/editors/zed/Cargo.toml --target wasm32-wasip1 --release
```

On Windows, pass `build/zed/Release/luau-lsp.exe` to `build.mjs`.

In Zed, disable the community Luau extension to avoid two Luau servers, run **zed: install dev extension**, and select `src/luau-lsp/editors/zed`. Zed compiles the Rust adapter when installing the development extension. The Rust build embeds the bridge, connector script, and merged definitions, and extracts them into Zed’s extension work directory. Set `lsp.luau-lsp.settings.binary.path` to the absolute path of the native executable you built (or put it on PATH as `roblox-live-lsp`). The `dist` folder is required when rebuilding the extension.

After installing or rebuilding the dev extension, run **editor: restart language server** from the command palette while a Luau buffer is active. Zed can stop the server during a rebuild without restarting it.

## Connections

Open code actions (**Cmd+.** on macOS, **Ctrl+.** on Windows/Linux) and select **Roblox Live LSP**. It opens a persistent notification with connection selection, the executor connector, and disconnect controls. **Refresh remote types** is a separate code action.

The connector opens as a file in Zed. On Windows/Linux, the Zed CLI (`zed.exe`/`zed`) must be on PATH when the editor does not support `window/showDocument`.

The panel returns after each action. Click **Dismiss** or the notification’s **×** to close it; it stays closed until you open it again. Opening it repeatedly does not create duplicate panels. Status updates after actions or **Refresh status**, since Zed notifications cannot be updated in place. Closing the connection selector also dismisses the panel.

You can also select the source through `lsp.luau-lsp.settings.luau-lsp.dataModel` in Zed settings. Set `provider` to `none` to disconnect and clear the active DataModel.

For an executor connection using the default listener, run:

```lua
loadstring(game:HttpGet("http://127.0.0.1:1373/script"))({
    host = "127.0.0.1:1373",
    syncBytecode = true,
})
```

The executor listener defaults to `127.0.0.1:1373` and tries the next ten ports if occupied. Source selection is exclusive: an executor connecting while external or remote mode is selected does not replace it. Auto-detection is off by default. Connection events appear in Zed's language-server logs.

Zed settings example:

```json
{
  "lsp": {
    "luau-lsp": {
      "settings": {
        "binary": { "path": "/absolute/path/to/luau-lsp" },
        "luau-lsp": {
          "platform": { "type": "roblox" },
          "dataModel": {
            "provider": "executor",
            "autoDetect": false,
            "pid": 0,
            "executorPort": 1373,
            "listenHost": "127.0.0.1",
            "remoteUrl": ""
          },
          "remoteTypes": { "enabled": true },
          "completion": { "inferInstanceCollections": true },
          "bytecode": { "provider": "stub" }
        }
      }
    }
  }
}
```

Providers are `executor`, `external` (Windows), `remote`, `auto`, or `none`. For automatic Windows attachment, select `external` and set `autoDetect` to `true`; otherwise set `pid` explicitly. A remote URL points to another Roblox Live LSP relay, for example `http://192.168.1.20:1373`.

For LAN executor access, set `listenHost` to a LAN address or `0.0.0.0`, restart the server, and change the connector's host to that machine's LAN address. Only expose the listener on trusted networks. The bridge does not modify firewall rules. Restart after changing the listener port or address; provider/type settings update without restarting.

`bytecode.provider` accepts `stub`, `luacid`, `luaexpert`, `fission`, and `shiny`. Local providers accept `bytecode.fission.endpoint` or `bytecode.shiny.endpoint`; otherwise their existing installers download the executable. Hosted providers receive the selected modules' bytecode. Set `LUAU_LSP_LUACID_API_KEY` in Zed's launch environment for an optional Luacid key; it is not written to disk.

If Node is not on Zed's PATH, set `settings.bridge.node_path` to its absolute path. `settings.bridge.path` and `settings.binary.path` override the embedded bridge and select the native executable. Keep the native binary and definitions from the same checkout. This adapter does not silently download the upstream server, which lacks the live-provider extensions.

Long strings beginning with `--!check` use embedded Luau syntax highlighting, including `[=[…]=]` delimiters. Ordinary strings retain string coloring.

## Storage and editor differences

The bridge uses `roblox-live-lsp/zed` inside macOS Application Support, Windows LocalAppData, or Linux's user cache directory. `ROBLOX_LSP_STORAGE` overrides that location. Generated module sources stay in the native server's memory. When navigating to one, the bridge creates a read-only cache file because Zed has no VS Code text-document content provider. HTTP source caches and local decompiler downloads also live in this directory.

This bridge handles executor and relay connections; the upstream Studio-plugin proxy is a separate integration.

## Verification

After building the bridge and native server:

```sh
node src/luau-lsp/editors/zed/bridge/test.mjs
cargo check --manifest-path src/luau-lsp/editors/zed/Cargo.toml --target wasm32-wasip1
npm exec --yes --package=tree-sitter-cli@0.25.10 -- node src/luau-lsp/editors/zed/test-highlighting.mjs
```

The integration check launches the real native server and checks the panel and refresh code actions, panel persistence, duplicate prevention and dismissal, and tests connector generation, executor autocomplete/disconnect, decompiled module types and source navigation, HTTP types, remote relay/disconnect, and listener cleanup. It uses a synthetic DataModel and does not require a running Roblox client.
