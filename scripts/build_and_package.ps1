$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")
$vsix = Join-Path (Get-Location) "roblox-live-lsp-win32-x64.vsix"

Write-Host "Building luau-lsp CLI..." -ForegroundColor Green
cmake --build src/luau-lsp/build --target Luau.LanguageServer.CLI --config Release
if ($LASTEXITCODE -ne 0) {
    throw "luau-lsp build failed with exit code $LASTEXITCODE"
}

Write-Host "Preparing extension binaries..." -ForegroundColor Green
$null = New-Item -ItemType Directory -Force -Path "src/luau-lsp/editors/code/bin"
Copy-Item -Path "src/luau-lsp/build/Release/luau-lsp.exe" -Destination "src/luau-lsp/editors/code/bin/server.exe" -Force
Remove-Item -Path "src/luau-lsp/editors/code/bin/external.exe" -ErrorAction SilentlyContinue

Write-Host "Packaging extension..." -ForegroundColor Green
Copy-Item README.md, LICENSE.md -Destination src/luau-lsp/editors/code -Force
Push-Location src/luau-lsp/editors/code
try {
    npm run package
    if ($LASTEXITCODE -ne 0) {
        throw "NPM package bundle failed with exit code $LASTEXITCODE"
    }
    
    npx -y @vscode/vsce package --target win32-x64 --out $vsix
    if ($LASTEXITCODE -ne 0) {
        throw "vsce packaging failed with exit code $LASTEXITCODE"
    }
}
finally {
    Pop-Location
}

Write-Host "Build and package complete!" -ForegroundColor Green
