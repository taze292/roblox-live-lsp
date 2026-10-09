const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');
const { randomUUID } = require('node:crypto');
const root = path.resolve(__dirname, '../src/luau-lsp/editors/code');
const extensionRequire = createRequire(path.join(root, 'package.json'));
const ts = extensionRequire('typescript');

async function main() {
  const notifications = [];
  const handlers = new Map();
  const activeChanges = [];
  let heartbeat;
  const exports = {};
  vm.runInNewContext(ts.transpileModule(fs.readFileSync(path.join(root, 'src/executor.ts'), 'utf8'), {
    compilerOptions: { module: ts.ModuleKind.CommonJS, target: ts.ScriptTarget.ES2022, esModuleInterop: true },
  }).outputText, {
    exports, console, process, Buffer, Promise, setTimeout, clearTimeout,
    setInterval: (fn) => { heartbeat = fn; return 1; }, clearInterval() {},
    require: (name) => {
      if (name === 'vscode') return {
        workspace: { getConfiguration: () => ({ get: (key, fallback) => key === 'executorPort' ? 0 : fallback }) },
        window: { showErrorMessage: (message) => { throw new Error(message); } },
      };
      if (name === './localLspDiscovery') return { EXECUTOR_PORT_RANGE: 1 };
      if (name === './lz4') return {};
      return extensionRequire(name);
    },
  });
  const client = {
    info() {}, onNotification: (method, handler) => { handlers.set(method, handler); return { dispose() {} }; },
    sendNotification: (method, params) => notifications.push({ method, params }),
  };
  await exports.startExecutorServer(client, {}, { onActiveChanged: (client) => activeChanges.push(client?.id) });
  const base = `http://127.0.0.1:${exports.getExecutorPort()}`;
  async function post(route, session, body) {
    const response = await fetch(base + route, {
      method: 'POST', headers: { 'Content-Type': 'application/json', 'x-roblox-lsp-session': session }, body: JSON.stringify(body),
    });
    assert.equal(response.status, 200, await response.text());
  }
  async function connect(name) {
    const session = randomUUID();
    await post('/data', session, { type: 'initialize', datamodelInfo: { name, className: 'DataModel', debugId: name, children: [] } });
    return session;
  }
  try {
    assert.match(exports.generateConnectorScript('localhost:1373'), /syncBytecode = true/);
    const manifest = JSON.parse(fs.readFileSync(path.join(root, 'package.json'), 'utf8'));
    assert.equal(manifest.contributes.configuration.properties['luau-lsp.dataModel.syncBytecode'].default, true);
    assert.equal(manifest.contributes.configuration.properties['luau-lsp.completion.inferInstanceCollections'].default, true);
    exports.setExecutorSelected(false);
    const externalCount = notifications.length;
    const inactive = await connect('TestPlayer');
    assert.equal(exports.getActiveExecutorClient(), undefined);
    await post('/data', inactive, { type: 'update', diff: [] });
    await post('/data', inactive, { type: 'bytecode', modules: [] });
    const info = await (await fetch(base + '/relay/info')).json();
    assert.ok(info.clients.every((c) => !c.isActive));
    await post('/disconnect', inactive, {});
    assert.equal(notifications.length, externalCount, 'Inactive executor must never publish or clear external data');
    exports.setExecutorSelected(true);
    const first = await connect('TestPlayer');
    await post('/data', first, { type: 'update', diff: [{ type: 'add', parentDebugId: 'TestPlayer', info: {
      name: 'DummyPlayer', className: 'Player', debugId: 'dummy-player', children: [], childrenComplete: true,
      characterDebugId: 'character-one',
    } }] });
    await post('/data', first, { type: 'update', diff: [{ type: 'character', debugId: 'dummy-player', characterDebugId: 'character-two' }] });
    assert.equal(exports.getActiveExecutorClient().nodeIndex.get('dummy-player').characterDebugId, 'character-two');
    const characterTree = await (await fetch(base + '/relay/data')).json();
    assert.equal(characterTree.Children[0].CharacterDebugId, 'character-two');
    const expand = handlers.get('$/executor/expand');
    expand({ debugId: 'dummy-player', selector: '#KeyObtain', depth: 2 });
    const queryCommand = await (await fetch(base + '/commands', { headers: { 'x-roblox-lsp-session': first } })).json();
    assert.deepEqual(queryCommand, { type: 'expand', debugId: 'dummy-player', selector: '#KeyObtain', depth: 2 });
    expand({ debugId: 'dummy-player', selector: '#KeyObtain', depth: 2 });
    expand({ debugId: 'dummy-player', selector: '#OtherKey', depth: 2 });
    const nextCommand = await (await fetch(base + '/commands', { headers: { 'x-roblox-lsp-session': first } })).json();
    assert.equal(nextCommand.selector, '#OtherKey', 'Identical queries are throttled, distinct queries remain separate');
    const second = await connect('OtherPlayer');
    exports.setActiveExecutorClient(exports.getConnectedExecutorClients().find((c) => c.id.endsWith(first)).id);
    const before = notifications.length;
    await post('/disconnect', second, {});
    assert.equal(notifications.length, before, 'Removing an inactive client must preserve the active tree');
    await post('/disconnect', first, {});
    assert.equal(notifications.at(-1).method, '$/plugin/clear');
    assert.equal(activeChanges.at(-1), undefined);

    const replacement = await connect('TestPlayer');
    await connect('OtherPlayer');
    exports.setActiveExecutorClient(exports.getConnectedExecutorClients().find((c) => c.id.endsWith(replacement)).id);
    exports.removeExecutorClient(exports.getActiveExecutorClient().id);
    assert.equal(notifications.at(-1).params.tree.Name, 'OtherPlayer');
    assert.equal(activeChanges.at(-1), exports.getActiveExecutorClient().id);
    exports.getActiveExecutorClient().lastSeen = new Date(0);
    heartbeat();
    assert.equal(notifications.at(-1).method, '$/plugin/clear');
    assert.equal(exports.getConnectedExecutorClients().length, 0);
    assert.equal(activeChanges.at(-1), undefined);
    console.log('Executor cleanup passed: disconnect, inactive removal, active replacement, heartbeat timeout');
  } finally {
    exports.stopExecutorServer();
  }
}
main().catch((error) => { console.error(error); process.exitCode = 1; });
