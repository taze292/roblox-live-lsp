const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const { randomUUID } = require('node:crypto');
const vscode = require('vscode');

exports.run = async () => {
  const workspace = vscode.workspace.workspaceFolders[0].uri;
  await vscode.extensions.getExtension('upio.roblox-live-lsp').activate();
  const server = http.createServer((_req, res) => res.end('return { RemoteMarker = function(): string return "ok" end }'));
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = vscode.workspace.getConfiguration('luau-lsp.dataModel').get('executorPort');
  const session = randomUUID();
  async function post(route, body) {
    const response = await fetch(`http://127.0.0.1:${port}${route}`, {
      method: 'POST', headers: { 'Content-Type': 'application/json', 'x-roblox-lsp-session': session }, body: JSON.stringify(body),
    });
    assert.equal(response.status, 200, await response.text());
  }
  const uri = vscode.Uri.joinPath(workspace, 'remote-smoke.luau');
  const source = `local repo = "http://127.0.0.1:${server.address().port}/"\nlocal Library = loadstring(game:HttpGet(repo .. "Library.lua"))()\nLibrary.`;
  await vscode.workspace.fs.writeFile(uri, Buffer.from(source));
  await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri));
  async function completion() {
    const deadline = Date.now() + 20000;
    while (Date.now() < deadline) {
      const result = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, new vscode.Position(2, 8));
      if (result?.items.some((item) => (typeof item.label === 'string' ? item.label : item.label.label) === 'RemoteMarker')) return;
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
    assert.fail('RemoteMarker missing: ' + vscode.languages.getDiagnostics(uri).map((d) => d.message).join('; '));
  }
  try {
    await completion();
    for (let i = 0; i < 2; i++) {
      await post('/data', { type: 'initialize', datamodelInfo: { name: 'game', className: 'DataModel', debugId: 'test-game', children: [] } });
      await new Promise((resolve) => setTimeout(resolve, 300));
      await completion();
    }
    await post('/disconnect', {});
    await new Promise((resolve) => setTimeout(resolve, 300));
    await completion();
    fs.writeFileSync(path.join(workspace.fsPath, 'remote-smoke-result.json'), JSON.stringify({ passed: true, afterSync: true, afterDisconnect: true }, null, 2));
  } finally {
    server.close();
    await post('/disconnect', {});
  }
};
