import path from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';
import { EventEmitter as Events } from 'node:events';

let connection;
let configuration = {};
const events = new Events();
export const registeredCommands = new Map();
export const State = { Running: 2 };
export class Disposable {
  constructor(dispose) { this.dispose = dispose; }
}
export const Uri = {
  file: (value) => ({ fsPath: value, toString: () => pathToFileURL(value).href }),
  parse: (value) => ({ fsPath: fileURLToPath(value), toString: () => value }),
  joinPath: (base, ...parts) => Uri.file(path.join(base.fsPath, ...parts)),
};
export function initializeEditor(client, config) {
  connection = client;
  configuration = config;
}
export function configure(config) {
  configuration = config;
  events.emit('configuration', { affectsConfiguration: () => true });
}
export function lookup(key, fallback) {
  if (Object.hasOwn(configuration, key)) return configuration[key];
  return key.split('.').reduce((value, part) => value?.[part], configuration) ?? fallback;
}
export const workspace = {
  isTrusted: true,
  getConfiguration: (section = '') => ({
    get: (key, fallback) => lookup([section.replace(/^luau-lsp\.?/, ''), key].filter(Boolean).join('.'), fallback),
  }),
  onDidChangeConfiguration: (handler) => {
    events.on('configuration', handler);
    return new Disposable(() => events.off('configuration', handler));
  },
};
const show = (type, message) => connection?.sendNotification('window/showMessage', { type, message });
export const window = {
  activeTextEditor: undefined,
  showErrorMessage: (message) => show(1, message),
  showWarningMessage: (message) => show(2, message),
  showInformationMessage: (message) => show(3, message),
  showInputBox: async () => {
    await show(3, 'Set LUAU_LSP_LUACID_API_KEY in the bridge environment to use an API key.');
    return undefined;
  },
};
export const commands = {
  registerCommand: (name, handler) => {
    registeredCommands.set(name, handler);
    return new Disposable(() => registeredCommands.delete(name));
  },
  executeCommand: async (name, ...args) => registeredCommands.get(name)?.(...args),
};
export class MarkdownString {
  constructor(value) { this.value = value; }
}
export class Range {
  constructor(start, end) { Object.assign(this, { start, end }); }
}
export class Hover {
  constructor(contents, range) { Object.assign(this, { contents, range }); }
}
