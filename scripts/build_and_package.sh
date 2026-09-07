#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

GREEN='\033[0;32m'
RED='\033[0;31m'
NC='\033[0m'

log() { echo -e "${GREEN}$1${NC}"; }
err() { echo -e "${RED}$1${NC}" >&2; exit 1; }

# Detect CPU count for parallel builds
JOBS=${BUILD_JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}
case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) TARGET=darwin-arm64 ;;
    Darwin-x86_64) TARGET=darwin-x64 ;;
    Linux-x86_64) TARGET=linux-x64 ;;
    Linux-aarch64) TARGET=linux-arm64 ;;
    *) err "Unsupported native packaging platform" ;;
esac

# --- Step 1: Configure & build luau-lsp ---
log "Configuring luau-lsp..."
cmake_args=(-DCMAKE_BUILD_TYPE=Release)
if [[ "$TARGET" == darwin-* ]]; then
    cmake_args+=(-DCMAKE_OSX_ARCHITECTURES="$(uname -m)")
fi
cmake -S "$ROOT_DIR/src/luau-lsp" -B "$ROOT_DIR/src/luau-lsp/build" \
    "${cmake_args[@]}"

log "Building luau-lsp CLI (${JOBS} jobs)..."
cmake --build "$ROOT_DIR/src/luau-lsp/build" \
    --target Luau.LanguageServer.CLI \
    --config Release \
    -j "$JOBS"

# --- Step 2: Copy binary into extension ---
log "Preparing extension binaries..."
EXT_BIN="$ROOT_DIR/src/luau-lsp/editors/code/bin"
mkdir -p "$EXT_BIN"

BUILT_BIN="$ROOT_DIR/src/luau-lsp/build/luau-lsp"
if [ ! -f "$BUILT_BIN" ]; then
    # Some generators put it under Release/
    BUILT_BIN="$ROOT_DIR/src/luau-lsp/build/Release/luau-lsp"
fi
[ -f "$BUILT_BIN" ] || err "Cannot find built luau-lsp binary!"

cp "$BUILT_BIN" "$EXT_BIN/server"
chmod +x "$EXT_BIN/server"
log "Copied $(du -h "$EXT_BIN/server" | cut -f1) binary to bin/server"

# Note: the external provider is Windows-only (uses wininet/psapi). On macOS, use executor or remote provider.

# --- Step 3: Install deps & package extension ---
log "Installing extension dependencies..."
cd "$ROOT_DIR/src/luau-lsp/editors/code"
cp "$ROOT_DIR/README.md" "$ROOT_DIR/LICENSE.md" .

npm ci

log "Bundling extension..."
npm run package

log "Creating VSIX..."
VSIX="$ROOT_DIR/roblox-live-lsp-$TARGET.vsix"
npx -y @vscode/vsce package --allow-missing-repository --target "$TARGET" --out "$VSIX"

[ -f "$VSIX" ] || err "VSIX not found after packaging!"
log "Done! Package: $VSIX ($(du -h "$VSIX" | cut -f1))"
