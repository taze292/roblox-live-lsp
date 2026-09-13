const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vscode = require('vscode');

exports.run = async () => {
  const started = Date.now();
  const workspace = vscode.workspace.workspaceFolders[0].uri;
  const extension = vscode.extensions.getExtension('upio.roblox-live-lsp');
  assert.ok(extension);
  await extension.activate();
  const activatedMs = Date.now() - started;
  const uri = vscode.Uri.joinPath(workspace, 'smoke.luau');
  const text = 'local Players = cloneref(game:GetService("Players"))\nlocal PlayerModule = require(Players.LocalPlayer.PlayerScripts.PlayerModule)\nPlayerModule:';
  await vscode.workspace.fs.writeFile(uri, Buffer.from(text));
  const document = await vscode.workspace.openTextDocument(uri);
  await vscode.window.showTextDocument(document);
  const cursor = new vscode.Position(2, 'PlayerModule:'.length);
  let labels = [];
  while (Date.now() - started < 60000) {
    const result = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, cursor);
    labels = result?.items.map((item) => typeof item.label === 'string' ? item.label : item.label.label) ?? [];
    if (labels.includes('GetControls')) break;
    await new Promise((resolve) => setTimeout(resolve, 200));
  }
  assert.ok(labels.includes('GetControls'), `Missing PlayerModule completion: ${labels}`);
  const completionMs = Date.now() - started;
  const definitions = await vscode.commands.executeCommand('vscode.executeDefinitionProvider', uri, new vscode.Position(1, text.split('\n')[1].lastIndexOf('PlayerModule') + 2));
  const target = definitions?.map((location) => location.targetUri ?? location.uri).find((uri) => uri.scheme === 'luau-internal-source');
  assert.ok(target, 'Require definition must point to an internal module');
  const source = await vscode.workspace.openTextDocument(target);
  assert.match(source.getText(), /GetControls/);
  const report = { passed: true, activatedMs, completionMs, methods: labels, sourceScheme: target.scheme };
  fs.writeFileSync(path.join(workspace.fsPath, 'smoke-result.json'), JSON.stringify(report, null, 2));
  console.log(JSON.stringify(report));
};
