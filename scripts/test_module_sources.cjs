const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const http = require('node:http');
const { createRequire } = require('node:module');
const root = path.resolve(__dirname, '../src/luau-lsp/editors/code');
const extensionRequire = createRequire(path.join(root, 'package.json'));
const ts = extensionRequire('typescript');

async function main() {
  const received = [];
  let hangStarted;
  const server = http.createServer(async (req, res) => {
    let body = '';
    for await (const chunk of req) body += chunk;
    received.push({ body, headers: req.headers });
    if (req.url === '/hang') { hangStarted(); return; }
    res.writeHead(req.url === '/fail' ? 503 : 200, { 'Content-Type': 'text/plain' });
    res.end('return { GetControls = function(self) return 42 end }');
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const endpoint = `http://127.0.0.1:${server.address().port}/decompile`;
  const settings = new Map([['provider', 'stub'], ['fission.endpoint', endpoint]]);
  const callbacks = {};
  const notifications = [];
  let sourceReceived;
  let stateChanged;
  let configChanged;
  const vscode = {
    workspace: {
      isTrusted: true,
      getConfiguration: () => ({ get: (key, fallback) => settings.get(key) ?? fallback }),
      onDidChangeConfiguration: (fn) => { configChanged = fn; return {}; },
    },
    commands: { registerCommand: () => ({}) },
    window: { showWarningMessage() {} },
    Disposable: class { constructor(dispose) { this.dispose = dispose; } },
  };
  const exports = {};
  vm.runInNewContext(ts.transpileModule(fs.readFileSync(path.join(root, 'src/moduleSource.ts'), 'utf8'), {
    compilerOptions: { module: ts.ModuleKind.CommonJS, target: ts.ScriptTarget.ES2022 },
  }).outputText, {
    exports, Buffer, process, AbortController, AbortSignal, setTimeout, clearTimeout,
    require: (name) => name === 'vscode' ? vscode : name === 'vscode-languageclient/node' ? { State: { Running: 2 } } : extensionRequire(name),
  });
  const client = {
    state: 2, warn() {},
    onDidChangeState: (fn) => { stateChanged = fn; return {}; },
    onNotification: (name, fn) => { callbacks[name] = fn; return {}; },
    sendNotification: async (name, params) => {
      notifications.push({ name, params });
      if (name === '$/roblox/moduleSource') sourceReceived?.(params);
    },
  };
  const disposables = exports.registerModuleSources({ globalStorageUri: { fsPath: '/unused' }, secrets: { get: async () => undefined } }, client);
  try {
    for (const provider of ['luacid', 'luaexpert', 'fission', 'shiny']) {
      const source = await exports.decompileModule(provider, 'ZHVtbXk=', AbortSignal.timeout(2000), endpoint, 'test-key');
      assert.match(source, /GetControls/);
      const request = received.at(-1);
      assert.equal(request.body, provider === 'luaexpert' ? '{"script":"ZHVtbXk="}' : 'ZHVtbXk=');
      assert.equal(request.headers['content-type'], provider === 'luaexpert' ? 'application/json' : 'text/plain');
      assert.equal(request.headers.authorization, provider === 'luacid' ? 'Bearer test-key' : undefined);
    }
    await assert.rejects(exports.decompileModule('luacid', 'ZHVtbXk=', AbortSignal.timeout(2000), endpoint.replace('/decompile', '/fail')), /503/);
    assert.match(exports.localDecompilerAsset('shiny', 'win32', 'x64').url, /ActualMasterOogway\/shiny\/releases\/latest\/download\/medal-x86_64.exe$/);
    assert.match(exports.localDecompilerAsset('fission', 'darwin', 'arm64').url, /SecondNewtonLaw\/Fission\/releases\/latest\/download\/fission-server-macos-arm64$/);
    assert.throws(() => exports.localDecompilerAsset('fission', 'linux', 'arm64'), /no release/);

    stateChanged({ newState: 2 });
    assert.equal(notifications.at(-1).params.enabled, false);
    const count = received.length;
    callbacks['$/roblox/decompileModule']({ id: 1, uri: 'internal://bytecode/test/Module.luau', bytecode: 'ZHVtbXk=' });
    await new Promise(setImmediate);
    assert.equal(received.length, count);
    settings.set('provider', 'fission');
    configChanged({ affectsConfiguration: () => true });
    assert.equal(notifications.at(-1).params.enabled, true);
    const result = new Promise((resolve) => { sourceReceived = resolve; });
    callbacks['$/roblox/decompileModule']({ id: 2, uri: 'internal://bytecode/test/Module.luau', bytecode: 'ZHVtbXk=' });
    assert.equal((await result).id, 2);

    settings.set('fission.endpoint', endpoint.replace('/decompile', '/hang'));
    configChanged({ affectsConfiguration: () => true });
    const started = new Promise((resolve) => { hangStarted = resolve; });
    callbacks['$/roblox/decompileModule']({ id: 3, uri: 'internal://bytecode/test/Module.luau', bytecode: 'ZHVtbXk=' });
    await started;
    settings.set('provider', 'stub');
    configChanged({ affectsConfiguration: () => true });
    await new Promise((resolve) => setTimeout(resolve, 30));
    assert.equal(notifications.filter((n) => n.name === '$/roblox/moduleSource').length, 1);
    console.log('Module source checks passed: four API formats, release targets, errors, default stubs, provider switching and cancellation');
  } finally {
    disposables.forEach((item) => item.dispose?.());
    server.closeAllConnections();
    await new Promise((resolve) => server.close(resolve));
  }
}
main().catch((error) => { console.error(error); process.exitCode = 1; });
