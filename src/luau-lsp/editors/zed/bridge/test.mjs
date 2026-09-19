import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { fileURLToPath, pathToFileURL } from 'node:url';
import path from 'node:path';
import os from 'node:os';
import fs from 'node:fs/promises';
import { spawn } from 'node:child_process';
import http from 'node:http';
import { randomUUID } from 'node:crypto';
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const require = createRequire(path.join(root, '../code/package.json'));
const { createMessageConnection, StreamMessageReader, StreamMessageWriter } = require('vscode-jsonrpc/node');
// Luau bytecode for: return { ModuleStubField = true }
const moduleBytecode = 'CwMBD01vZHVsZVN0dWJGaWVsZAABAQAAAQIAA0EAAAA2AAIAFgACAAMDAQEBCAEAAQAAAAABAAEYAAAAAQAAAAAAAA==';
const delay = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const waitFor = async (check) => {
  for (let i = 0; i < 100; i++) {
    if (await check()) return;
    await delay(100);
  }
  throw new Error('Timed out waiting for bridge result');
};
const portReservation = http.createServer();
await new Promise((resolve) => portReservation.listen(0, '127.0.0.1', resolve));
const port = portReservation.address().port;
await new Promise((resolve) => portReservation.close(resolve));
const temporary = await fs.mkdtemp(path.join(os.tmpdir(), 'zed-bridge-test-'));
const openedFile = path.join(temporary, 'opened.json');
const preload = path.join(temporary, 'opener.cjs');
await fs.writeFile(preload, `
const cp = require('node:child_process');
const original = cp.execFile;
cp.execFile = function (command, args, ...rest) {
  if (!['/usr/bin/open', 'zed', 'zed.exe'].includes(command)) return original.call(this, command, args, ...rest);
  require('node:fs').writeFileSync(${JSON.stringify(openedFile)}, JSON.stringify({ command, args }));
  rest.at(-1)(null, '', '');
};
`);
let config = { platform: { type: 'roblox' }, index: { enabled: false }, sourcemap: { enabled: true },
  dataModel: { provider: 'executor', executorPort: port }, remoteTypes: { enabled: true } };
const fixture = path.join(root, 'dist/globalTypes.d.luau');
const child = spawn(process.execPath, ['--require', preload, path.join(root, 'dist/bridge.cjs'), path.join(root, 'dist', process.platform === 'win32' ? 'server.exe' : 'server'),
  'lsp', '--no-flags-enabled', `--definitions:@roblox=${fixture}`], {
  env: { ...process.env, ROBLOX_LSP_CONFIG: JSON.stringify(config), ROBLOX_LSP_STORAGE: temporary },
  stdio: ['pipe', 'pipe', 'pipe'],
});
let stderr = '';
child.stderr.on('data', (data) => { stderr += data; });
const client = createMessageConnection(new StreamMessageReader(child.stdout), new StreamMessageWriter(child.stdin));
let choose = 'Disconnect';
let opened;
let rejectShowDocument = false;
let showDocumentCalls = 0;
client.onRequest('workspace/configuration', () => [config]);
let panelPrompt;
let panelCount = 0;
client.onRequest('window/showMessageRequest', (params) => {
  if (!params.actions.some((action) => action.title === 'Dismiss')) return params.actions.find((action) => action.title === choose);
  panelCount++;
  return new Promise((resolve) => { panelPrompt = { ...params, resolve }; });
});
async function panelAction(title) {
  const previous = panelCount;
  const current = panelPrompt;
  panelPrompt = undefined;
  current.resolve(title ? { title } : null);
  if (title && title !== 'Dismiss') await waitFor(() => panelCount > previous);
}

client.onRequest('window/showDocument', ({ uri }) => {
  showDocumentCalls++;
  if (rejectShowDocument) throw new (require('vscode-jsonrpc/node').ResponseError)(-32601, 'Unrecognized method window/showDocument');
  opened = uri;
  return { success: true };
});
client.onRequest('client/registerCapability', () => null);
const logs = [];
client.onNotification((method, params) => { if (method === 'window/logMessage') logs.push(params.message); });
client.listen();
let remoteTree;
const web = http.createServer((req, res) => {
  if (req.url === '/relay/data') {
    if (!remoteTree) { res.writeHead(204).end(); return; }
    res.setHeader('Content-Type', 'application/json');
    res.end(JSON.stringify(remoteTree));
  } else if (req.url === '/decompile') { res.end('return { DecompiledField = true }'); }
  else { res.end('return { BridgeRemoteField = true }'); }
});
await new Promise((resolve) => web.listen(0, '127.0.0.1', resolve));
const webUrl = `http://127.0.0.1:${web.address().port}`;
config.bytecode = { provider: 'fission', fission: { endpoint: `${webUrl}/decompile` } };
const uri = pathToFileURL(path.join(temporary, 'test.luau')).href;
let version = 1;
async function setText(text) {
  await client.sendNotification('textDocument/didChange', { textDocument: { uri, version: ++version }, contentChanges: [{ text }] });
}
async function completions(text) {
  await setText(text);
  const lines = text.split('\n');
  const result = await client.sendRequest('textDocument/completion', { textDocument: { uri }, position: { line: lines.length - 1, character: lines.at(-1).length } });
  return (Array.isArray(result) ? result : result?.items || []).map((item) => item.label);
}
async function checkCodeActions() {
  const actions = await client.sendRequest('textDocument/codeAction', { textDocument: { uri }, range: { start: { line: 0, character: 0 }, end: { line: 0, character: 0 } }, context: { diagnostics: [], only: ['source'] } });
  const controls = actions.filter((action) => action.title.startsWith('Roblox Live LSP'));
  assert.equal(controls.length, 1);
  assert.equal(controls[0].command.command, 'roblox-live-lsp.panel');
  const refresh = actions.filter((action) => action.command?.command === 'luau-lsp.refreshRemoteTypes');
  assert.equal(refresh.length, 1);
  assert.equal(refresh[0].title, 'Refresh remote types');
}
const node = (name, className, children = []) => ({ name, className, children, debugId: randomUUID(), childrenComplete: true });
const headers = { 'Content-Type': 'application/json', 'x-roblox-lsp-session': randomUUID() };
async function post(route, body = {}) {
  const response = await fetch(`http://127.0.0.1:${port}${route}`, { method: 'POST', headers, body: JSON.stringify(body) });
  assert.equal(response.status, 200, await response.text());
}
try {
  const initialized = await client.sendRequest('initialize', { processId: process.pid, rootUri: pathToFileURL(temporary).href,
    capabilities: { workspace: { configuration: true }, window: { showDocument: { support: true } } } });
  assert.ok(initialized.capabilities.executeCommandProvider.commands.includes('roblox-live-lsp.connections'));
  await client.sendNotification('initialized', {});
  await client.sendNotification('textDocument/didOpen', { textDocument: { uri, languageId: 'luau', version, text: 'workspace.' } });
  await waitFor(() => fetch(`http://127.0.0.1:${port}/script`).then((response) => response.ok).catch(() => false));
  await client.sendRequest('workspace/executeCommand', { command: 'roblox-live-lsp.connector' });
  assert.match(await fs.readFile(fileURLToPath(opened), 'utf8'), /syncBytecode = true/);
  await checkCodeActions();
  await client.sendNotification('workspace/didChangeConfiguration', { settings: {} });
  await waitFor(() => logs.filter((line) => line === 'Roblox Live LSP source: executor').length >= 2);
  const part = node('BridgePart', 'Part');
  const module = { ...node('BridgeModule', 'ModuleScript'), bytecode: moduleBytecode };
  await post('/data', { type: 'initialize', datamodelInfo: node('game', 'DataModel', [node('Workspace', 'Workspace', [part, module])]) });
  await waitFor(async () => (await completions('workspace.')).includes('BridgePart'));
  await checkCodeActions();
  const moduleUse = 'local module = require(game.Workspace.BridgeModule)\nmodule.';
  await waitFor(async () => (await completions(moduleUse)).includes('DecompiledField'));
  const location = await client.sendRequest('textDocument/definition', { textDocument: { uri }, position: { line: 0, character: 37 } });
  const target = Array.isArray(location) ? location[0] : location;
  assert.ok(target, 'Module definition is missing');
  const sourceFile = fileURLToPath(target.targetUri || target.uri);
  assert.match(await fs.readFile(sourceFile, 'utf8'), /DecompiledField/);
  if (process.platform !== 'win32') assert.equal((await fs.stat(sourceFile)).mode & 0o222, 0);
  await post('/disconnect');
  await waitFor(async () => !(await completions('workspace.')).includes('BridgePart'));
  await checkCodeActions();
  const remoteSource = `local library = loadstring(game:HttpGet("${webUrl}/library"))()\nlibrary.`;
  await waitFor(async () => (await completions(remoteSource)).includes('BridgeRemoteField'));
  config = { ...config, dataModel: { ...config.dataModel, provider: 'remote', remoteUrl: webUrl } };
  remoteTree = { Name: 'Game', ClassName: 'DataModel', Children: [{ Name: 'Workspace', ClassName: 'Workspace', Children: [{ Name: 'RelayPart', ClassName: 'Part', Children: [] }] }] };
  await client.sendNotification('workspace/didChangeConfiguration', { settings: {} });
  await waitFor(async () => (await completions('workspace.')).includes('RelayPart'));
  remoteTree = undefined;
  await waitFor(async () => !(await completions('workspace.')).includes('RelayPart'));
  await client.sendRequest('workspace/executeCommand', { command: 'roblox-live-lsp.connections' });
  await checkCodeActions();
  await client.sendRequest('workspace/executeCommand', { command: 'roblox-live-lsp.panel' });
  await waitFor(() => panelPrompt);
  const firstPanel = panelCount;
  await client.sendRequest('workspace/executeCommand', { command: 'roblox-live-lsp.panel' });
  assert.equal(panelCount, firstPanel, 'Opening twice must not duplicate the panel');
  assert.match(panelPrompt.message, /Disconnected/);
  await completions('workspace.');
  choose = 'Use executor connection';
  await panelAction('Connections…');
  assert.match(panelPrompt.message, /Waiting for executor/);
  choose = 'Disconnect';
  rejectShowDocument = true;
  await panelAction('Open executor connector');
  const launch = JSON.parse(await fs.readFile(openedFile, 'utf8'));
  assert.deepEqual(launch, process.platform === 'darwin'
    ? { command: '/usr/bin/open', args: ['-a', 'Zed', fileURLToPath(opened)] }
    : { command: process.platform === 'win32' ? 'zed.exe' : 'zed', args: [fileURLToPath(opened)] });
  const unsupportedCalls = showDocumentCalls;
  await panelAction('Open executor connector');
  assert.equal(showDocumentCalls, unsupportedCalls, 'Do not retry an unsupported editor method');
  assert.match(await fs.readFile(fileURLToPath(opened), 'utf8'), /syncBytecode = true/);
  assert.ok(!panelPrompt.actions.some((action) => action.title === 'Refresh remote types'));
  await client.sendRequest('workspace/executeCommand', { command: 'luau-lsp.refreshRemoteTypes' });
  await panelAction('Disconnect');
  assert.match(panelPrompt.message, /Disconnected/);
  await panelAction('Refresh status');
  const dismissed = panelCount;
  await panelAction('Dismiss');
  await delay(100);
  assert.equal(panelCount, dismissed, 'Dismissed panels must stay closed');
  await client.sendRequest('workspace/executeCommand', { command: 'roblox-live-lsp.panel' });
  await waitFor(() => panelPrompt);
  const closed = panelCount;
  await panelAction(null);
  await delay(100);
  assert.equal(panelCount, closed, 'Closing the notification must keep it closed');
  await client.sendRequest('shutdown', null);
  await client.sendNotification('exit');
  await new Promise((resolve) => child.once('exit', resolve));
  assert.equal(child.exitCode, 0, stderr);
  await assert.rejects(fetch(`http://127.0.0.1:${port}/relay/info`));
  console.log('PASS: handshake, single panel action, persistent controls and dismissal, connector, executor autocomplete/disconnect, decompiler + source navigation, HTTP types, remote relay/disconnect, shutdown');
} catch (error) {
  console.error(logs.join('\n'));
  throw error;
} finally {
  client.dispose(); child.kill(); web.closeAllConnections();
  await new Promise((resolve) => web.close(resolve));
  await fs.rm(temporary, { recursive: true, force: true });
  if (stderr) process.stderr.write(stderr);
}
