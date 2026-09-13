const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');
const extensionRoot = path.resolve(__dirname, '../src/luau-lsp/editors/code');
const ts = createRequire(path.join(extensionRoot, 'package.json'))('typescript');

async function main() {
  const settings = new Map();
  const commands = new Map();
  const listeners = [];
  const notifications = [];
  const handlers = new Map();
  const statusBar = { show() {}, hide() {} };
  let choice;
  let pickerItems;
  const vscode = {
    ConfigurationTarget: { Global: 1, Workspace: 2 },
    QuickPickItemKind: { Separator: -1 },
    StatusBarAlignment: { Left: 1 },
    ThemeColor: class {},
    ThemeIcon: class {},
    MarkdownString: class { appendMarkdown() {} },
    Uri: { file: (fsPath) => ({ fsPath }) },
    commands: { registerCommand: (name, fn) => { commands.set(name, fn); return {}; } },
    window: {
      createStatusBarItem: () => statusBar,
      showQuickPick: async (items) => { pickerItems = items; return items.find((item) => item.label.includes(choice)); },
      showInputBox: async () => '4321',
      showInformationMessage() {},
    },
    workspace: {
      workspaceFolders: [],
      onDidChangeConfiguration: (fn) => { listeners.push(fn); return {}; },
      getConfiguration: (section) => ({
        get: (key, fallback) => settings.get(`${section}.${key}`) ?? fallback,
        inspect: () => undefined,
        update: async (key, value) => {
          settings.set(`${section}.${key}`, value);
          for (const listener of listeners)
            await listener({ affectsConfiguration: (name) => name === `${section}.${key}` });
        },
      }),
    },
  };
  let activeExecutor;
  let executorSelected = true;
  let executorCallbacks;
  const executor = {
    startExecutorServer: async (_client, _context, callbacks) => { executorCallbacks = callbacks; },
    getActiveExecutorClient: () => executorSelected ? activeExecutor : undefined,
    setExecutorSelected: (selected) => { executorSelected = selected; },
    setActiveExecutorClient: () => { executorSelected = true; },
    setDmReaderRelayInfo() {},
    setRemoteRelayInfo() {},
    getConnectedExecutorClients: () => activeExecutor ? [activeExecutor] : [],
    getExecutorPort: () => undefined,
  };
  const exports = {};
  const source = fs.readFileSync(path.join(extensionRoot, 'src/roblox.ts'), 'utf8');
  const code = ts.transpileModule(source, { compilerOptions: { module: ts.ModuleKind.CommonJS, target: ts.ScriptTarget.ES2022 } }).outputText;
  vm.runInNewContext(code, {
    exports, console, setTimeout, clearTimeout,
    process: { platform: 'win32', env: {}, pid: 1 },
    require: (name) => {
      if (name === 'vscode') return vscode;
      if (name === 'undici') return { fetch: () => new Promise(() => {}) };
      if (name === './executor') return executor;
      if (name === './localLspDiscovery') return { discoverOtherCursorLspInstances: async () => [] };
      if (name === 'child_process') return { exec: (_cmd, callback) => callback(null, '[]', '') };
      if (['path', 'os', 'fs', 'http'].includes(name)) return require(name);
      return {};
    },
  });
  const client = {
    info() {},
    onNotification: (method, handler) => handlers.set(method, handler),
    sendNotification: async (method, params) => {
      if (method === '$/roblox/attachProcess') {
        assert.ok(handlers.has('$/roblox/dmReaderInfo'));
        assert.ok(handlers.has('$/roblox/dmReaderTreeChanged'));
      }
      notifications.push({ method, params });
    },
  };
  const ctx = { client };
  const context = { subscriptions: [] };
  await exports.onActivate(ctx, context);
  await exports.postLanguageServerStart(ctx, context);
  const attachment = () => notifications.filter((n) => n.method === '$/roblox/attachProcess').at(-1).params;
  assert.equal(attachment().pid, 0);
  assert.equal(attachment().autoDetect, false);
  assert.ok(!statusBar.text.includes('Auto Detect'));

  choice = 'Auto Detect';
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.equal(attachment().autoDetect, true);
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.equal(attachment().autoDetect, false);
  choice = 'Enter PID Manually';
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.equal(attachment().pid, 4321);
  assert.equal(attachment().autoDetect, false);

  const config = vscode.workspace.getConfiguration('luau-lsp.dataModel');
  await config.update('autoDetect', true);
  assert.equal(attachment().pid, 0);
  assert.equal(attachment().autoDetect, true);
  await config.update('autoDetect', false);
  assert.equal(attachment().pid, 0);
  assert.equal(attachment().autoDetect, false);

  activeExecutor = { id: 'one', username: 'TestPlayer', userId: 123 };
  executorCallbacks.onConnected(activeExecutor);
  assert.equal(statusBar.text, '$(link) Roblox Live LSP - TestPlayer (Executor)');
  activeExecutor.userId = undefined;
  activeExecutor.connectedAt = new Date();
  choice = 'Enter PID Manually';
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.equal(executorSelected, false);
  choice = 'nothing';
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.ok(!pickerItems.find((item) => item.description === 'Executor').label.includes('$(check)'));
  choice = 'TestPlayer';
  await commands.get('luau-lsp.selectRobloxPid')();
  assert.equal(executorSelected, true);
  assert.equal(attachment().pid, 0);
  assert.equal(attachment().autoDetect, false);
  const beforeDetach = notifications.length;
  await handlers.get('$/roblox/dmReaderInfo')({ status: 'disconnected' });
  assert.equal(notifications.length, beforeDetach, 'Late external detach must preserve executor tree');
  activeExecutor = { id: 'two' };
  executorCallbacks.onActiveChanged(activeExecutor);
  assert.equal(statusBar.text, '$(link) Roblox Live LSP - Executor');
  activeExecutor = undefined;
  executorCallbacks.onDisconnected('two');
  assert.match(statusBar.text, /Select a process/);

  console.log('External connection checks passed: default off, toggle, manual PID, settings, executor connect/switch/disconnect');
}
main().catch((error) => { console.error(error); process.exitCode = 1; });
