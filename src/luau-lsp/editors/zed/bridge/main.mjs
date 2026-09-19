import { createMessageConnection, StreamMessageReader, StreamMessageWriter } from 'vscode-jsonrpc/node';
import { spawn, execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { EventEmitter } from 'node:events';
import { promises as fs } from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { createHash } from 'node:crypto';
import { pathToFileURL } from 'node:url';
import * as host from './editor.mjs';
import * as executor from '../../code/src/executor.ts';
import { registerRemoteTypes } from '../../code/src/remoteTypes.ts';
import { registerModuleSources } from '../../code/src/moduleSource.ts';

async function main() {
  const [server, ...args] = process.argv.slice(2);
  if (!server) throw new Error('Usage: node bridge.cjs /path/to/luau-lsp lsp [arguments]');
  const directory = path.dirname(process.argv[1]);
  const storage = process.env.ROBLOX_LSP_STORAGE || path.join(
    process.platform === 'win32' ? (process.env.LOCALAPPDATA || os.homedir())
      : process.platform === 'darwin' ? path.join(os.homedir(), 'Library', 'Application Support')
        : (process.env.XDG_CACHE_HOME || path.join(os.homedir(), '.cache')),
    'roblox-live-lsp', 'zed');
  await fs.mkdir(storage, { recursive: true });
  let configuration = JSON.parse(process.env.ROBLOX_LSP_CONFIG || '{}');
  const child = spawn(server, args, { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
  const editor = createMessageConnection(new StreamMessageReader(process.stdin), new StreamMessageWriter(process.stdout));
  const backend = createMessageConnection(new StreamMessageReader(child.stdout), new StreamMessageWriter(child.stdin));
  host.initializeEditor(editor, configuration);
  const state = new EventEmitter();
  const disposables = [];
  const internalToFile = new Map();
  const fileToInternal = new Map();
  let running = false;
  let panelOpen = false;
  let supportsShowDocument = false;
  let stopping = false;
  let source = 'none';
  let externalInfo;
  let remoteConnected = false;
  let generation = 0;
  let pollTimer;
  let connectionQueue = Promise.resolve();
  const log = (type, message) => editor.sendNotification('window/logMessage', { type, message });
  const client = {
    get state() { return running ? host.State.Running : 1; },
    sendNotification: (...params) => backend.sendNotification(...params),
    sendRequest: (...params) => backend.sendRequest(...params),
    onNotification: (...params) => backend.onNotification(...params),
    onDidChangeState: (handler) => {
      state.on('change', handler);
      return new host.Disposable(() => state.off('change', handler));
    },
    info: (message) => log(3, message), warn: (message) => log(2, message),
  };
  const context = {
    globalStorageUri: host.Uri.file(storage),
    asAbsolutePath: (name) => path.join(directory, name),
    secrets: { get: async () => process.env.LUAU_LSP_LUACID_API_KEY },
  };
  disposables.push(...registerRemoteTypes(context, client), ...registerModuleSources(context, client));

  async function clearSource() {
    generation++;
    clearTimeout(pollTimer);
    executor.setExecutorSelected(false);
    executor.setDmReaderRelayInfo();
    executor.setRemoteRelayInfo();
    externalInfo = undefined;
    remoteConnected = false;
    if (process.platform === 'win32') await backend.sendNotification('$/roblox/attachProcess', { pid: 0, autoDetect: false });
    await backend.sendNotification('$/plugin/clear');
  }

  function remotePoll(url, current) {
    let lastTree;
    const poll = async () => {
      try {
        const response = await fetch(`${url}/relay/data`, { signal: AbortSignal.timeout(5000) });
        if (current !== generation) return;
        if (response.status === 204) {
          if (lastTree) await backend.sendNotification('$/plugin/clear');
          lastTree = undefined;
          remoteConnected = false;
          executor.setRemoteRelayInfo({ url, connected: false });
        } else {
          if (!response.ok) throw new Error(`Remote relay returned HTTP ${response.status}`);
          const text = await response.text();
          if (current !== generation) return;
          const tree = JSON.parse(text);
          if (!tree || typeof tree.Name !== 'string' || !Array.isArray(tree.Children)) throw new Error('Invalid relay tree');
          if (lastTree !== text) await backend.sendNotification('$/executor/full', { tree });
          lastTree = text;
          remoteConnected = true;
          executor.setRemoteRelayInfo({ url, connected: true });
        }
      } catch (error) {
        if (current !== generation) return;
        if (lastTree) {
          await backend.sendNotification('$/plugin/clear');
          await log(2, `Remote relay disconnected: ${error}`);
        }
        lastTree = undefined;
        remoteConnected = false;
        executor.setRemoteRelayInfo({ url, connected: false });
      } finally {
        if (current === generation) pollTimer = setTimeout(poll, 2000);
      }
    };
    void poll();
  }

  async function selectSource(selection, id) {
    if (!['none', 'executor', 'external', 'remote'].includes(selection)) throw new Error('Invalid provider');
    const pid = id ?? host.lookup('dataModel.pid', 0);
    if (selection === 'external' && (process.platform !== 'win32' || !Number.isSafeInteger(pid) || pid < 0))
      throw new Error('External attachment requires Windows and a non-negative integer PID');
    let remote;
    if (selection === 'remote') {
      remote = new URL(host.lookup('dataModel.remoteUrl', ''));
      if (!['http:', 'https:'].includes(remote.protocol) || remote.username || remote.password) throw new Error('Invalid remote relay URL');
    }
    await clearSource();
    source = selection;
    if (selection === 'external') {
      await backend.sendNotification('$/roblox/attachProcess', {
        pid, autoDetect: id === undefined && host.lookup('dataModel.autoDetect', false) === true,
        versionHash: host.lookup('dataModel.versionHash', ''),
      });
    } else if (selection === 'executor') {
      if (id) executor.setActiveExecutorClient(id);
      else executor.setExecutorSelected(true);
    } else if (selection === 'remote') {
      remotePoll(remote.href.replace(/\/+$/, ''), generation);
    }
    await log(3, `Roblox Live LSP source: ${selection}`);
  }
  const select = (...args) => {
    const next = connectionQueue.then(() => selectSource(...args));
    connectionQueue = next.catch(() => {});
    return next;
  };
  async function configureConnection() {
    let provider = host.lookup('dataModel.provider', 'executor');
    if (provider === 'auto') provider = process.platform === 'win32' ? 'external' : 'executor';
    await select(provider);
  }

  function connectionStatus() {
    const active = executor.getActiveExecutorClient();
    return source === 'executor' ? (active ? `Executor connected: ${active.username || active.id}` : 'Waiting for executor')
      : source === 'external' ? (externalInfo ? `External connected: PID ${externalInfo.pid}` : 'External: no process attached')
        : source === 'remote' ? (remoteConnected ? 'Remote relay connected' : 'Remote relay disconnected') : 'Disconnected';
  }

  async function showConnections() {
    const choices = new Map([['Disconnect', ['none']], ['Use executor connection', ['executor']]]);
    for (const item of executor.getConnectedExecutorClients())
      choices.set(`Executor: ${item.username || item.id} (${item.id})`, ['executor', item.id]);
    if (process.platform === 'win32') {
      const { stdout } = await promisify(execFile)('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command',
        'Get-Process | Where-Object ProcessName -eq RobloxPlayerBeta | Select-Object Id,MainWindowTitle | ConvertTo-Json -Compress'],
      { windowsHide: true, timeout: 10000 });
      const processes = stdout.trim() ? JSON.parse(stdout) : [];
      for (const item of Array.isArray(processes) ? processes : [processes])
        if (Number.isSafeInteger(item.Id)) choices.set(`Roblox PID ${item.Id}: ${item.MainWindowTitle || 'Roblox'}`, ['external', item.Id]);
    }
    if (host.lookup('dataModel.remoteUrl', '')) choices.set('Use configured remote relay', ['remote']);
    const selected = await editor.sendRequest('window/showMessageRequest', {
      type: 3, message: `Roblox Live LSP — ${connectionStatus()}`,
      actions: [...choices.keys()].map((title) => ({ title })),
    });
    if (!selected || !choices.has(selected.title)) return false;
    await select(...choices.get(selected.title));
    return true;
  }

  function openPanel() {
    if (panelOpen || stopping) return null;
    panelOpen = true;
    const run = async () => {
      const controls = new Map([
        ['Connections…', 'roblox-live-lsp.connections'],
        ['Open executor connector', 'roblox-live-lsp.connector'],
        ['Disconnect', 'roblox-live-lsp.disconnect'],
        ['Refresh status', null],
        ['Dismiss', null],
      ]);
      while (!stopping) {
        const selected = await editor.sendRequest('window/showMessageRequest', {
          type: 3,
          message: `Roblox Live LSP — ${connectionStatus()}\nExecutor listener: ${executor.getExecutorPort() || 'unavailable'}`,
          actions: [...controls.keys()].map((title) => ({ title })),
        });
        if (!selected || selected.title === 'Dismiss' || !controls.has(selected.title)) return;
        const command = controls.get(selected.title);
        if (!command) continue;
        try {
          const result = await commands.get(command)();
          if (command === 'roblox-live-lsp.connections' && !result) return;
        } catch (error) {
          await host.window.showErrorMessage(`Roblox Live LSP: ${error.message || error}`);
        }
      }
    };
    void run().catch((error) => {
      if (!stopping) return log(1, `Roblox panel closed: ${error.message || error}`);
    }).finally(() => { panelOpen = false; });
    return null;
  }

  async function openFile(file, content) {
    await fs.mkdir(path.dirname(file), { recursive: true });
    await fs.writeFile(file, content, { mode: 0o600 });
    const uri = pathToFileURL(file).href;
    if (supportsShowDocument) {
      try {
        const result = await editor.sendRequest('window/showDocument', { uri, takeFocus: true });
        if (result?.success) return uri;
      } catch (error) {
        if (error.code !== -32601) throw error;
        supportsShowDocument = false;
      }
    }
    if (process.platform === 'darwin') await promisify(execFile)('/usr/bin/open', ['-a', 'Zed', file]);
    else await promisify(execFile)(process.platform === 'win32' ? 'zed.exe' : 'zed', [file], { windowsHide: true, timeout: 10000 });
    return uri;
  }
  const commands = new Map([
    ['roblox-live-lsp.panel', openPanel],
    ['roblox-live-lsp.connections', showConnections],
    ['roblox-live-lsp.connector', async () => {
      const port = executor.getExecutorPort();
      if (!port) throw new Error('Executor listener is unavailable');
      return openFile(path.join(storage, 'Connect.luau'), executor.generateConnectorScript(`127.0.0.1:${port}`));
    }],
    ['roblox-live-lsp.disconnect', () => select('none').then(() => null)],
    ['luau-lsp.refreshRemoteTypes', () => host.commands.executeCommand('luau-lsp.refreshRemoteTypes')],
    ['luau-lsp.activateRemoteType', (id) => host.commands.executeCommand('luau-lsp.activateRemoteType', id)],
  ]);
  async function materialize(value) {
    if (Array.isArray(value)) return Promise.all(value.map(materialize));
    if (!value || typeof value !== 'object') return value;
    for (const key of ['uri', 'targetUri']) {
      if (typeof value[key] === 'string' && value[key].startsWith('luau-internal-source://bytecode/')) {
        const uri = value[key];
        const content = await backend.sendRequest('luau-lsp/debug/viewInternalSource', { textDocument: { uri } });
        const file = path.join(storage, 'sources', `${createHash('sha256').update(uri).digest('hex')}.luau`);
        await fs.mkdir(path.dirname(file), { recursive: true });
        await fs.chmod(file, 0o600).catch((error) => { if (error.code !== 'ENOENT') throw error; });
        await fs.writeFile(file, content, { mode: 0o600 });
        await fs.chmod(file, 0o444);
        value[key] = pathToFileURL(file).href;
        internalToFile.set(uri, value[key]);
        fileToInternal.set(value[key], uri);
      }
    }
    for (const key of Object.keys(value))
      if (typeof value[key] === 'object') value[key] = await materialize(value[key]);
    return value;
  }

  function mapUris(value, mapping) {
    if (!value || typeof value !== 'object') return value;
    for (const key of Object.keys(value)) {
      if ((key === 'uri' || key === 'targetUri') && mapping.has(value[key])) value[key] = mapping.get(value[key]);
      else if (typeof value[key] === 'object') mapUris(value[key], mapping);
    }
    return value;
  }

  editor.onRequest(async (method, params, token) => {
    params = mapUris(params, fileToInternal);
    if (method === 'initialize') supportsShowDocument = params.capabilities?.window?.showDocument?.support === true;
    if (method === 'workspace/executeCommand' && commands.has(params.command)) return commands.get(params.command)(...(params.arguments || []));
    const result = await backend.sendRequest(method, params, token);
    if (method === 'initialize') {
      result.capabilities.executeCommandProvider = { commands: [...new Set([...(result.capabilities.executeCommandProvider?.commands || []), ...commands.keys()])] };
      const provider = result.capabilities.codeActionProvider;
      result.capabilities.codeActionProvider = { ...(typeof provider === 'object' ? provider : {}), codeActionKinds: [...new Set([...(provider?.codeActionKinds || []), 'source.roblox'])] };
    } else if (method === 'textDocument/codeAction' && (!params.context?.only || params.context.only.some((kind) => 'source.roblox'.startsWith(kind)))) {
      return [...(result || []),
        { title: 'Roblox Live LSP', kind: 'source.roblox', command: { title: 'Open Roblox Live LSP panel', command: 'roblox-live-lsp.panel' } },
        { title: 'Refresh remote types', kind: 'source.roblox', command: { title: 'Refresh remote types', command: 'luau-lsp.refreshRemoteTypes' } },
      ];
    }
    return materialize(result);
  });
  editor.onNotification(async (method, params) => {
    try {
      params = mapUris(params, fileToInternal);
      if (method === 'initialized') {
        await backend.sendNotification(method, params);
        running = true;
        state.emit('change', { newState: host.State.Running });
        await configureConnection();
        await executor.startExecutorServer(client, context, {
          onConnected: (item) => log(3, `Executor connected: ${item.username || item.id}`),
          onDisconnected: (id) => log(3, `Executor disconnected: ${id}`),
        }, { host: host.lookup('dataModel.listenHost', '127.0.0.1'), configureFirewall: false });
        return;
      }
      if (method === 'workspace/didChangeConfiguration') {
        const values = await editor.sendRequest('workspace/configuration', { items: [{ section: 'luau-lsp' }] });
        configuration = values?.[0]?.['luau-lsp'] || values?.[0] || {};
        host.configure(configuration);
        await configureConnection();
      }
      if (method === 'exit') return stop(0);
      await backend.sendNotification(method, params);
    } catch (error) {
      await host.window.showErrorMessage(`Roblox Live LSP: ${error.message || error}`);
    }
  });
  backend.onRequest((method, params, token) => {
    if (method === 'workspace/configuration') return params.items.map(({ section }) => section === 'luau-lsp' ? configuration : host.lookup(section?.replace(/^luau-lsp\.?/, '') || '', null));
    return editor.sendRequest(method, params, token);
  });
  backend.onNotification((method, params) => editor.sendNotification(method, mapUris(params, internalToFile)));
  backend.onNotification('$/roblox/dmReaderTreeChanged', async () => {
    if (source !== 'external') return;
    await backend.sendNotification('$/roblox/applyPendingPluginData', {});
    executor.invalidateDmReaderRelayTree();
  });
  backend.onNotification('$/roblox/dmReaderInfo', async (info) => {
    if (source !== 'external') return;
    if (info.status === 'disconnected') {
      externalInfo = undefined;
      executor.setDmReaderRelayInfo();
      await backend.sendNotification('$/plugin/clear');
    } else if (info.status === 'done') {
      const changed = externalInfo?.pid !== info.pid;
      externalInfo = info;
      executor.setDmReaderRelayInfo(info);
      if (changed) await log(3, `External connected: PID ${info.pid}`);
    } else if (info.status === 'warning') await log(2, info.message || 'External provider warning');
  });
  function stop(code) {
    if (stopping) return;
    stopping = true;
    generation++;
    clearTimeout(pollTimer);
    executor.stopExecutorServer();
    for (const disposable of disposables) disposable.dispose();
    editor.dispose(); backend.dispose(); child.kill();
    process.exitCode = code;
    setTimeout(() => process.exit(code), 100).unref();
  }
  child.on('error', (error) => { console.error(error); stop(1); });
  child.on('exit', (code) => stop(code || 0));
  editor.onClose(() => stop(0));
  process.stdin.on('end', () => stop(0));
  process.on('SIGTERM', () => stop(0));
  process.on('SIGINT', () => stop(0));
  backend.listen(); editor.listen();
}
main().catch((error) => { console.error(error); process.exit(1); });
