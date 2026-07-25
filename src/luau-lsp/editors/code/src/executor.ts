import * as vscode from "vscode";
import * as crypto from "crypto";
import express from "express";
import type { Server } from "http";
import * as path from "path";
import * as fs from "fs";
import * as os from "os";
import type { LanguageClient } from "vscode-languageclient/node";
import { decompressLz4Block } from "./lz4";

// Types matching the executor's serialization format
interface ExecutorNode {
  name: string;
  className: string;
  children: ExecutorNode[];
  debugId: string;
  bytecode?: string; // base64-encoded bytecode for ModuleScripts
}

interface AddDiff {
  type: "add";
  parentDebugId: string;
  info: ExecutorNode;
}

interface RemoveDiff {
  type: "remove";
  debugId: string;
  parentDebugId?: string;
}

interface UpdateDiff {
  type: "update";
  debugId: string;
  info: ExecutorNode;
  parentDebugId?: string;
}

type Diff = AddDiff | RemoveDiff | UpdateDiff;

// State
let executorServer: Server | undefined;
let currentDataModel: ExecutorNode | null = null;
const originValidator = crypto.randomUUID();
let executorStubsDir: string | undefined;

// Tree helpers
function findNode(node: ExecutorNode, debugId: string): ExecutorNode | undefined {
  if (node.debugId === debugId) return node;
  for (const child of node.children) {
    const found = findNode(child, debugId);
    if (found) return found;
  }
  return undefined;
}

function findParentNode(node: ExecutorNode, childDebugId: string): ExecutorNode | undefined {
  for (const child of node.children) {
    if (child.debugId === childDebugId) return node;
    const found = findParentNode(child, childDebugId);
    if (found) return found;
  }
  return undefined;
}

// Convert executor format to Studio Plugin format (PluginNode)
function toPluginTree(node: ExecutorNode): any {
  const result: any = {
    Name: node.name,
    ClassName: node.className,
    Children: node.children.map(toPluginTree),
  };
  if (node.bytecode) {
    result.Bytecode = node.bytecode;
  }
  return result;
}

// Apply diffs to the current DataModel state
function applyDiffs(diffs: Diff[]): void {
  if (!currentDataModel) return;

  for (const diff of diffs) {
    switch (diff.type) {
      case "add": {
        const parent = findNode(currentDataModel, diff.parentDebugId);
        if (parent) parent.children.push(diff.info);
        break;
      }
      case "remove": {
        const parent = diff.parentDebugId
          ? findNode(currentDataModel, diff.parentDebugId)
          : findParentNode(currentDataModel, diff.debugId);
        if (parent) {
          parent.children = parent.children.filter((c) => c.debugId !== diff.debugId);
        }
        break;
      }
      case "update": {
        // Remove from old parent
        const oldParent = findParentNode(currentDataModel, diff.debugId);
        if (oldParent) {
          oldParent.children = oldParent.children.filter((c) => c.debugId !== diff.debugId);
        }
        // Add to new parent if not removed from DataModel
        if (diff.parentDebugId) {
          const newParent = findNode(currentDataModel, diff.parentDebugId);
          if (newParent) newParent.children.push(diff.info);
        }
        break;
      }
    }
  }
}

// Decode incoming payload (supports LZ4 compressed or raw JSON)
function decodePayload(req: express.Request): string {
  const body = req.body as Buffer;
  const encoding = req.headers["x-content-encoding"];
  
  if (encoding === "lz4") {
    const uncompressedSize = parseInt(req.headers["x-uncompressed-size"] as string, 10);
    if (!uncompressedSize || isNaN(uncompressedSize)) {
      throw new Error("Missing X-Uncompressed-Size header for LZ4 data");
    }
    return decompressLz4Block(body, uncompressedSize).toString("utf8");
  }
  
  return body.toString("utf8");
}

// Send the current DataModel to the LSP
function sendTreeToLsp(client: LanguageClient): void {
  if (!currentDataModel) return;
  const pluginTree = toPluginTree(currentDataModel);
  client.sendNotification("$/executor/full", {
    tree: pluginTree,
    stubsDir: executorStubsDir ?? "",
  });
}

export interface ExecutorCallbacks {
  onConnected?: () => void;
  onDisconnected?: () => void;
}

export const startExecutorServer = async (
  client: LanguageClient | undefined,
  context: vscode.ExtensionContext,
  callbacks?: ExecutorCallbacks,
): Promise<void> => {
  if (executorServer || !client) return;

  const config = vscode.workspace.getConfiguration("luau-lsp.dataModel");
  const port = config.get<number>("executorPort", 1373);

  // Create stubs directory for bytecode processing
  const tempDir = path.join(
    os.tmpdir(),
    `roblox-lsp-executor-${process.pid}`,
    "stubs",
  );
  await fs.promises.mkdir(tempDir, { recursive: true });
  executorStubsDir = tempDir;

  const app = express();
  app.use(express.raw({ type: "*/*", limit: "10mb" }));

  // Validator endpoint — executor polls this to get the origin token
  app.get("/uuid_validator", (_req, res) => {
    res.json({ OriginValidator: originValidator });
  });

  // Serve the Connect.luau script
  app.get("/script", async (_req, res) => {
    try {
      const scriptPath = context.asAbsolutePath("Connect.luau");
      const script = await fs.promises.readFile(scriptPath, "utf8");
      res.setHeader("Content-Type", "text/plain; charset=utf-8");
      res.send(script);
    } catch (error) {
      console.error("Failed to serve Connect.luau", error);
      res.status(500).send("Failed to load script");
    }
  });

  // Data endpoint — receives DataModel snapshots/diffs
  app.post("/data", async (req, res) => {
    try {
      const payload = decodePayload(req);
      const parsed = JSON.parse(payload);

      switch (parsed.type) {
        case "initialize":
          currentDataModel = parsed.datamodelInfo;
          sendTreeToLsp(client);
          callbacks?.onConnected?.();
          break;

        case "update":
          if (Array.isArray(parsed.diff)) {
            applyDiffs(parsed.diff);
            sendTreeToLsp(client);
          }
          break;

        default:
          res.status(400).send("Unknown request type");
          return;
      }

      res.status(200).send("OK");
    } catch (error) {
      console.error("Failed to handle executor request", error);
      res.status(500).send("Internal error");
    }
  });

  // Start server with retry on port conflict
  const tryListen = (targetPort: number, retriesLeft: number): Promise<number> => {
    return new Promise((resolve, reject) => {
      const server = app.listen(targetPort)
        .on("listening", () => {
          executorServer = server;
          resolve(targetPort);
        })
        .on("error", (err: any) => {
          if (err.code === "EADDRINUSE" && retriesLeft > 0) {
            resolve(tryListen(targetPort + 1, retriesLeft - 1));
          } else {
            reject(err);
          }
        });
    });
  };

  try {
    const actualPort = await tryListen(port, 10);
    client.info(`Executor server started on port ${actualPort}`);
  } catch (err) {
    vscode.window.showErrorMessage(
      `Failed to start executor server: ${err}`,
    );
  }
};

export const stopExecutorServer = (): void => {
  if (executorServer) {
    executorServer.close();
    executorServer = undefined;
  }
  currentDataModel = null;
  executorStubsDir = undefined;
};

export const isExecutorConnected = (): boolean => {
  return currentDataModel !== null;
};

export const getExecutorPort = (): number | undefined => {
  if (!executorServer) return undefined;
  const addr = executorServer.address();
  if (addr && typeof addr === "object") return addr.port;
  return undefined;
};

export const getOriginValidator = (): string => originValidator;
