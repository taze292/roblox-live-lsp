import * as assert from "assert";
import * as vscode from "vscode";
import { createServer } from "http";
import type { AddressInfo } from "net";

import { customizeRunOnActorCompletions } from "../../autoCheck";
import { discoverOtherCursorLspInstances } from "../../localLspDiscovery";
import { remoteTypeCallAt } from "../../remoteTypes";

suite("Extension Test Suite", () => {
  test("Sample test", () => {
    assert.strictEqual(-1, [1, 2, 3].indexOf(5));
    assert.strictEqual(-1, [1, 2, 3].indexOf(0));
  });

  test("run_on_actor completion inserts a checked string snippet", () => {
    const item = new vscode.CompletionItem("run_on_actor");
    item.insertText = "run_on_actor(actor, source)";

    customizeRunOnActorCompletions([item]);

    const insertText = (item as vscode.CompletionItem).insertText;
    assert.ok(insertText instanceof vscode.SnippetString);
    assert.strictEqual(
      insertText.value,
      "run_on_actor(${1:actor}, [[\n--!check\n$0\n]])",
    );
  });

  test("remote type cache refresh covers the whole HTTP call", () => {
    const source =
      'local value = loadstring(game:HttpGet("https://example.com/a.lua"))()';
    const range = remoteTypeCallAt(source, source.indexOf("example.com"));

    assert.deepStrictEqual(range, [
      source.indexOf("game:HttpGet"),
      source.indexOf("))") + 1,
    ]);
  });

  test("discovers a remote advertised by another Cursor window", async () => {
    const server = createServer((request, response) => {
      if (request.url !== "/relay/info") {
        response.writeHead(404).end();
        return;
      }
      response.setHeader("Content-Type", "application/json");
      response.end(
        JSON.stringify({
          connected: true,
          username: "upioisstinky",
          userId: 123,
          upstreamUrl: "http://10.0.0.41:1373",
        }),
      );
    });
    await new Promise<void>((resolve, reject) => {
      server.once("error", reject);
      server.listen(0, "127.0.0.1", resolve);
    });

    try {
      const port = (server.address() as AddressInfo).port;
      const instances = await discoverOtherCursorLspInstances(port);
      assert.deepStrictEqual(instances[0], {
        relayUrl: `http://127.0.0.1:${port}`,
        connectUrl: "http://10.0.0.41:1373",
        connected: true,
        username: "upioisstinky",
        userId: 123,
      });
    } finally {
      await new Promise<void>((resolve, reject) =>
        server.close((error) => (error ? reject(error) : resolve())),
      );
    }
  });
});
