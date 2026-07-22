$ErrorActionPreference = "Continue"

Write-Host "Building luau-lsp CLI..." -ForegroundColor Green
cmake --build src/luau-lsp/build --target Luau.LanguageServer.CLI --config Release
if ($LASTEXITCODE -ne 0) {
    throw "luau-lsp build failed with exit code $LASTEXITCODE"
}

Write-Host "Building dm-reader..." -ForegroundColor Green
cmake --build src/dm-reader/build --config Release
if ($LASTEXITCODE -ne 0) {
    throw "dm-reader build failed with exit code $LASTEXITCODE"
}

Write-Host "Preparing extension binaries..." -ForegroundColor Green
$null = New-Item -ItemType Directory -Force -Path "src/luau-lsp/editors/code/bin"
Copy-Item -Path "src/luau-lsp/build/Release/luau-lsp.exe" -Destination "src/luau-lsp/editors/code/bin/server.exe" -Force
Copy-Item -Path "src/dm-reader/build/Release/dm-reader.exe" -Destination "src/luau-lsp/editors/code/bin/dm-reader.exe" -Force
Copy-Item -Path "src/luau-lsp/build/Release/luau-lsp.exe" -Destination "luau-lsp.exe" -Force
Copy-Item -Path "src/dm-reader/build/Release/dm-reader.exe" -Destination "dm-reader.exe" -Force

Write-Host "Packaging extension..." -ForegroundColor Green
Push-Location src/luau-lsp/editors/code
try {
    npm run package
    if ($LASTEXITCODE -ne 0) {
        throw "NPM package bundle failed with exit code $LASTEXITCODE"
    }
    
    npx -y @vscode/vsce package
    if ($LASTEXITCODE -ne 0) {
        throw "vsce packaging failed with exit code $LASTEXITCODE"
    }
}
finally {
    Pop-Location
}

Write-Host "Copying VSIX package to workspace root..." -ForegroundColor Green
Move-Item -Path "src/luau-lsp/editors/code/luau-lsp-*.vsix" -Destination "." -Force

Write-Host "Build and package complete!" -ForegroundColor Green
