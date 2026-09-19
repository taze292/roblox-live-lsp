const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vscode = require('vscode');

exports.run = async () => {
  await vscode.extensions.getExtension('upio.roblox-live-lsp').activate();
  const root = vscode.workspace.workspaceFolders[0].uri;
  const uri = vscode.Uri.joinPath(root, 'environment-globals.luau');
  await vscode.workspace.fs.writeFile(uri, Buffer.from('getgenv().Hello = "top 10 aura"\nprint(Hello)'));
  const document = await vscode.workspace.openTextDocument(uri);
  await vscode.window.showTextDocument(document);
  async function waitFor(check, message) {
    const deadline = Date.now() + 15000;
    while (Date.now() < deadline) {
      if (await check()) return;
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
    assert.fail(message);
  }
  async function replace(source) {
    const edit = new vscode.WorkspaceEdit();
    edit.replace(uri, new vscode.Range(document.positionAt(0), document.positionAt(document.getText().length)), source);
    assert.ok(await vscode.workspace.applyEdit(edit));
  }
  await replace('getgenv().Hello = "top 10 aura"\nHello:');
  await waitFor(async () => {
    const result = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, new vscode.Position(1, 6));
    return result?.items.some((item) => (typeof item.label === 'string' ? item.label : item.label.label) === 'sub');
  }, 'Assigned environment global has no string completions');
  await replace('getgenv().Hello = "top 10 aura"\nlocal value: string = Hello\nprint(value)');
  await new Promise((resolve) => setTimeout(resolve, 500));
  assert.ok(!vscode.languages.getDiagnostics(uri).some((item) => item.severity === vscode.DiagnosticSeverity.Error));
  await replace('getgenv()["Settings"] = { Enabled = true }\nSettings.');
  await waitFor(async () => {
    const result = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, new vscode.Position(1, 9));
    return result?.items.some((item) => (typeof item.label === 'string' ? item.label : item.label.label) === 'Enabled');
  }, 'Environment global property completion missing');
  await replace('print(Settings)');
  await waitFor(() => vscode.languages.getDiagnostics(uri).some((item) => /Unknown (global|symbol).*Settings/i.test(item.message)),
    'Removed environment assignment left a stale global');
  fs.writeFileSync(path.join(root.fsPath, 'environment-globals-result.json'), JSON.stringify({ passed: true, typedGlobal: true, completion: true, removal: true }, null, 2));
};
