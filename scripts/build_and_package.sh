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
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)

# --- Step 1: Configure & build luau-lsp ---
log "Configuring luau-lsp..."
cmake -S "$ROOT_DIR/src/luau-lsp" -B "$ROOT_DIR/src/luau-lsp/build" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$(uname -m)"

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

# Note: dm-reader is Windows-only (uses wininet/psapi). On macOS, use executor or remote provider.

# --- Step 3: Install deps & package extension ---
log "Installing extension dependencies..."
cd "$ROOT_DIR/src/luau-lsp/editors/code"

if [ -f "package-lock.json" ]; then
    npm ci 2>/dev/null || npm install
elif [ -f "pnpm-lock.yaml" ] && command -v pnpm &>/dev/null; then
    pnpm install --no-frozen-lockfile
else
    npm install
fi

log "Bundling extension..."
npm run package

log "Creating VSIX..."
npx -y @vscode/vsce package --allow-missing-repository

# --- Step 4: Move VSIX to root ---
log "Moving VSIX to workspace root..."
mv roblox-live-lsp-*.vsix "$ROOT_DIR/" 2>/dev/null || true

cd "$ROOT_DIR"
VSIX=$(ls -1t roblox-live-lsp-*.vsix 2>/dev/null | head -1)
if [ -n "$VSIX" ]; then
    log "Done! Package: $VSIX ($(du -h "$VSIX" | cut -f1))"
else
    err "VSIX not found after packaging!"
fi
