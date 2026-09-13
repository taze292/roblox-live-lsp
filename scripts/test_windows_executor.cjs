const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { randomUUID } = require('node:crypto');
const vscode = require('vscode');

exports.run = async () => {
  const workspace = vscode.workspace.workspaceFolders[0].uri;
  await vscode.extensions.getExtension('upio.roblox-live-lsp').activate();
  const port = vscode.workspace.getConfiguration('luau-lsp.dataModel').get('executorPort');
  const session = randomUUID();
  async function post(route, body) {
    const response = await fetch(`http://127.0.0.1:${port}${route}`, {
      method: 'POST', headers: { 'Content-Type': 'application/json', 'x-roblox-lsp-session': session }, body: JSON.stringify(body),
    });
    assert.equal(response.status, 200, await response.text());
  }
  const uri = vscode.Uri.joinPath(workspace, 'executor-smoke.luau');
  await vscode.workspace.fs.writeFile(uri, Buffer.from('workspace.'));
  await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri));
  async function waitForCompletion(present) {
    const deadline = Date.now() + 10000;
    while (Date.now() < deadline) {
      const result = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, new vscode.Position(0, 10));
      const labels = result?.items.map((item) => typeof item.label === 'string' ? item.label : item.label.label) ?? [];
      if (labels.includes('TestPlayerPart') === present && labels.includes('FindFirstChild')) return;
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
    assert.fail(`Departed client completion present should be ${present}`);
  }
  try {
    await post('/data', { type: 'initialize', datamodelInfo: {
      name: 'game', className: 'DataModel', debugId: 'test-game', children: [{
        name: 'Workspace', className: 'Workspace', debugId: 'test-workspace', children: [{
          name: 'TestPlayerPart', className: 'Part', debugId: 'test-part', children: [],
        }],
      }],
    } });
    await waitForCompletion(true);
    await post('/disconnect', {});
    await waitForCompletion(false);
    const report = { passed: true, connectedCompletion: true, staleCompletionRemoved: true, builtinCompletionPreserved: true };
    fs.writeFileSync(path.join(workspace.fsPath, 'executor-smoke-result.json'), JSON.stringify(report, null, 2));
  } finally {
    await post('/disconnect', {});
  }
};
