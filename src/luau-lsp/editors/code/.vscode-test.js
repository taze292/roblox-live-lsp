const { defineConfig } = require("@vscode/test-cli");

module.exports = defineConfig({
  files: "out/test/**/*.test.js",
  // Electron cannot use its sandbox inside the root-run Linux CI container.
  launchArgs: [
    ...(process.env.CI && process.platform === "linux" ? ["--no-sandbox"] : []),
    ...(process.env.CI_JOB_ID && process.platform === "darwin"
      ? [`--user-data-dir=/tmp/roblox-live-lsp-${process.env.CI_JOB_ID}`]
      : []),
  ],
});
