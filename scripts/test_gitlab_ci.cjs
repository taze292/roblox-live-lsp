// Run after npm ci in src/luau-lsp/editors/code; no runner or network required.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { execFileSync } = require("node:child_process");
const root = path.resolve(__dirname, "..");
const yaml = require(require.resolve("js-yaml", { paths: [path.join(root, "src/luau-lsp/editors/code")] }));
const schema = yaml.DEFAULT_SCHEMA.extend(new yaml.Type("!reference", { kind: "sequence" }));
const read = (file) => fs.readFileSync(path.join(root, file), "utf8");
const ci = { ...yaml.load(read(".gitlab-ci.yml"), { schema }), ...yaml.load(read(".gitlab/maintenance.yml"), { schema }) };

assert.deepEqual(ci.workflow.rules, [
    { if: "$CI_COMMIT_TAG" },
    { if: '$CI_PIPELINE_SOURCE == "schedule"' },
    { if: '$CI_PIPELINE_SOURCE == "web"' },
    { when: "never" },
]);
assert.equal(ci.verify_native_linux, undefined);
assert.equal(ci.package_linux, undefined);
for (const name of ["verify_native_windows", "package_windows"]) {
    assert.deepEqual(ci[name].tags, ["roblox-live-lsp-windows-amd64"]);
    assert.equal(ci[name].resource_group, "local-windows");
    assert.deepEqual(ci[name].rules[0], { if: '$CI_COMMIT_REF_PROTECTED != "true"', when: "never" });
}

assert.equal(ci[".linux"].image, "node:22-trixie");
assert.deepEqual(ci[".linux"].variables, { CC: "clang", CXX: "clang++" });
assert(ci[".linux"].before_script.some(line => /\bclang\b/.test(line)));
assert(!read(".gitlab-ci.yml").includes("MARKETPLACE_TOKEN"));
assert.equal(ci.publish_openvsx.rules[1].if, '$CI_COMMIT_TAG && $OVSX_TOKEN');
for (const platform of ["windows", "macos"]) {
    const script = ci[`verify_native_${platform}`].script;
    const cd = script.findIndex((line) => /^(cd|Set-Location) src\/luau-lsp$/.test(line));
    const tests = script.filter((line) => line.includes("LanguageServer.Test") && !line.startsWith("cmake"));
    assert.equal(tests.length, 3);
    assert(cd >= 0 && tests.every((line) => script.indexOf(line) > cd && line.includes("../../build/")));
}
for (const name of ["publish_gitlab_release", "publish_openvsx"]) {
    assert.deepEqual(ci[name].tags, ["roblox-live-lsp-macos-arm64"]);
    assert.equal(ci[name].image, undefined);
    assert(ci[name].needs.some((need) => need.job === "package_macos" && need.optional && need.artifacts));
    assert.equal(ci[name].rules[0].if, "$MAINTENANCE");
    assert(!ci[name].script.join("\n").includes("--target"), "Publish the already-targeted VSIX unchanged");
}
assert.deepEqual(ci.verify_extension.tags, ["roblox-live-lsp-macos-arm64"]);
assert.equal(ci.verify_extension.image, undefined);
for (const name of ["verify_plugin", "lint_luau"])
    assert.equal(ci[name].rules[0].if, '$CI_PIPELINE_SOURCE == "web" && $RUN_LINUX_CHECKS == "true"');
assert(read("scripts/build_and_package.sh").includes('--target "$TARGET"'));
assert(read("scripts/build_and_package.ps1").includes("--target win32-x64"));
assert(!ci.package_windows.script.join("\n").includes("src/dm-reader"));
assert(!read("scripts/build_and_package.ps1").includes("src/dm-reader"));
assert(read("src/luau-lsp/editors/code/.vscodeignore").split("\n").includes("bin/external.exe"));
const windowsSetup = ci.package_windows.before_script.join("\n");
assert(windowsSetup.includes("https://nodejs.org/dist/v22.23.2/node-v22.23.2-win-x64.zip"));
assert(windowsSetup.includes("Get-FileHash $nodeArchive -Algorithm SHA256"));
assert(windowsSetup.includes('1177b4137ba5adaa56354ae40f1080c7450e8ae09cecb47da459d1c52ac99f97'));
const prefixSetup = windowsSetup.indexOf("New-Item -ItemType Directory -Force -Path $env:NPM_CONFIG_PREFIX");
assert(prefixSetup >= 0 && windowsSetup.indexOf("npx -y @vscode/vsce --version") > prefixSetup);
// macOS-only architecture flags must not accidentally enable Luau fuzz targets on Linux.
const configureScript = read("scripts/build_and_package.sh").split('log "Building luau-lsp CLI')[0];
for (const [system, arch] of [["Linux", "x86_64"], ["Linux", "aarch64"], ["Darwin", "arm64"], ["Darwin", "x86_64"]]) {
    const mocks = `uname() { if [ "$1" = -s ]; then echo ${system}; else echo ${arch}; fi; }\ncmake() { printf '%s\\n' "$@"; }\n`;
    const output = execFileSync("bash", ["-eu", "-c", mocks + configureScript], {
        cwd: path.join(root, "scripts"), encoding: "utf8", env: { ...process.env, BUILD_JOBS: "3" },
    });
    assert(output.includes("-DCMAKE_BUILD_TYPE=Release"));
    assert.equal(output.includes("-DCMAKE_OSX_ARCHITECTURES="), system === "Darwin");
    if (system === "Darwin") assert(output.includes(`-DCMAKE_OSX_ARCHITECTURES=${arch}`));
}
for (const name of ["verify_native_macos", "package_macos"]) {
    const job = ci[name];
    assert.deepEqual(job.tags, ["roblox-live-lsp-macos-arm64"]);
    assert.equal(job.image, undefined, "Shell runners use installed host tools, not a hosted VM image");
    assert.deepEqual(job.rules[0], {
        if: '$CI_PIPELINE_SOURCE == "merge_request_event" || $CI_COMMIT_REF_PROTECTED != "true"',
        when: "never",
    });
    assert(job.rules.filter(rule => rule.when !== "never").every(rule => rule.if.includes('$ENABLE_MACOS_CI == "true"')));
    assert.equal(job.resource_group, "local-macos");
}
for (const [name, job] of Object.entries(ci)) {
    if (!job.script || name.includes("windows")) continue;
    execFileSync("bash", ["-n"], { input: job.script.join("\n"), stdio: ["pipe", "pipe", "pipe"] });
}

// Execute the release shell with mocked network commands, with and without macOS.
for (const macos of [false, true]) {
    const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gitlab-ci-test-"));
    try {
        fs.mkdirSync(path.join(temp, "dist"));
        const targets = ["win32-x64", ...(macos ? ["darwin-arm64"] : [])];
        const files = targets.flatMap((target) => [`roblox-live-lsp-${target}.vsix`, `luau-lsp-${target}.zip`]);
        for (const file of files) fs.writeFileSync(path.join(temp, "dist", file), "fixture");
        const mock = `curl() {
    printf '%s\\n' "$@" >> "$UPLOAD_LOG"
    cat >> "$UPLOAD_AUTH_LOG"
    if [ "\${FAIL_UPLOAD:-}" = 1 ]; then return 56; fi
}
glab() { for arg in "$@"; do printf '%s\\n' "$arg"; done; }
`;
        const env = {
            ...process.env, CI_API_V4_URL: "https://gitlab.example/api/v4", CI_PROJECT_ID: "1", CI_COMMIT_TAG: "v1.2.3", CI_JOB_TOKEN: "test-only",
            UPLOAD_LOG: path.join(temp, "uploads"), UPLOAD_AUTH_LOG: path.join(temp, "auth"),
        };
        const output = execFileSync("bash", ["-eu", "-c", mock + ci.publish_gitlab_release.script.join("\n")], {
            cwd: temp,
            encoding: "utf8",
            env,
        });
        const args = output.trim().split("\n");
        assert.deepEqual(args.slice(0, 3), ["release", "create", "v1.2.3"]);
        const base = "https://gitlab.example/api/v4/projects/1/packages/generic/roblox-live-lsp/v1.2.3";
        assert.deepEqual(JSON.parse(args[args.indexOf("--assets-links") + 1]), files.sort().map(name => ({
            name, url: `${base}/${name}`, link_type: "package",
        })));
        const uploads = fs.readFileSync(env.UPLOAD_LOG, "utf8").trim().split("\n");
        for (const file of files) {
            const index = uploads.indexOf(`dist/${file}`);
            assert.equal(uploads[index - 1], "--upload-file");
            assert.equal(uploads[index + 1], `${base}/${file}`);
        }
        assert.equal(uploads.filter(arg => arg === "--retry-all-errors").length, files.length);
        assert(!uploads.includes("--insecure"));
        assert(!uploads.join("\n").includes("test-only"));
        assert.equal(fs.readFileSync(env.UPLOAD_AUTH_LOG, "utf8"), 'header = "JOB-TOKEN: test-only"\n'.repeat(files.length));
        assert.throws(() => execFileSync("bash", ["-eu", "-c", mock + ci.publish_gitlab_release.script.join("\n")], {
            cwd: temp, env: { ...env, FAIL_UPLOAD: "1" }, stdio: "pipe",
        }), error => error.status === 56 && error.stdout.length === 0);
        const published = execFileSync("bash", ["-eu", "-c",
            'npx() { test "$OVSX_PAT" = test-only; test "$1" = --yes; test "$2" = ovsx; test "$3" = publish; printf "%s\\n" "$4"; }\n' + ci.publish_openvsx.script[0]], {
            cwd: temp, encoding: "utf8", env: { ...process.env, OVSX_TOKEN: "test-only" },
        });
        assert.deepEqual(published.trim().split("\n"), files.filter(file => file.endsWith(".vsix")).map(file => `dist/${file}`).sort());
    } finally {
        fs.rmSync(temp, { recursive: true, force: true });
    }
}
console.log("GitLab CI checks passed (self-hosted release jobs, shell syntax, assets with/without macOS)");
