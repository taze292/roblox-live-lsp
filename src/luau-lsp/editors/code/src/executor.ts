import * as vscode from "vscode";
import * as crypto from "crypto";
import express from "express";
import type { Server } from "http";
import * as fs from "fs";
import * as os from "os";
import { exec } from "child_process";
import type { LanguageClient } from "vscode-languageclient/node";
import { decompressLz4Block } from "./lz4";
import { EXECUTOR_PORT_RANGE } from "./localLspDiscovery";

// Types matching the executor's serialization format
interface ExecutorNode {
  name: string;
  className: string;
  children: ExecutorNode[];
  debugId: string;
  childrenComplete: boolean;
  characterDebugId?: string;
  bytecode?: string; // base64-encoded bytecode for ModuleScripts
}

interface ExecutorBytecode {
  name: string;
  debugId: string;
  path: string[];
  bytecode: string;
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

interface CharacterDiff {
  type: "character";
  debugId: string;
  characterDebugId: string;
}

type Diff = AddDiff | RemoveDiff | UpdateDiff | CharacterDiff;

// --- Multi-client state ---

export interface ExecutorClient {
  id: string;
  dataModel: ExecutorNode;
  nodeIndex: Map<string, ExecutorNode>;
  parentIndex: Map<string, ExecutorNode>;
  pendingExpansions: Map<string, number>;
  username?: string;
  userId?: number;
  ip: string;
  connectedAt: Date;
  lastSeen: Date;
}

interface ExpandCommand {
  type: "expand";
  debugId: string;
  depth: number;
  selector?: string;
}

interface CommandWaiter {
  response: express.Response;
  timeout: NodeJS.Timeout;
}

let executorServer: Server | undefined;
let executorLspClient: LanguageClient | undefined;
const connectedClients = new Map<string, ExecutorClient>();
let activeClientId: string | undefined;
let executorSelected = true;
const originValidator = crypto.randomUUID();
let heartbeatInterval: NodeJS.Timeout | undefined;
let executorExpandDisposable: vscode.Disposable | undefined;
const commandQueues = new Map<string, ExpandCommand[]>();
const commandWaiters = new Map<string, CommandWaiter>();
let dmReaderRelayInfo:
  | { pid: number; username?: string; userId?: number }
  | undefined;
let remoteRelayInfo:
  | {
      url: string;
      connected: boolean;
      username?: string;
      userId?: number;
    }
  | undefined;
let dmReaderRelayTree: unknown;
let dmReaderRelayTreeDirty = true;

const CLIENT_TIMEOUT_MS = 60_000; // 1 minute without updates = stale

// Callbacks for UI updates
let _callbacks: ExecutorCallbacks | undefined;

// Convert executor format to Studio Plugin format (PluginNode)
function toPluginTree(node: ExecutorNode): any {
  const result: any = {
    Name: node.name,
    ClassName: node.className,
    DebugId: node.debugId,
    ChildrenComplete: node.childrenComplete,
    CharacterDebugId: node.characterDebugId,
    Children: node.children.map(toPluginTree),
  };
  if (node.bytecode) {
    result.Bytecode = node.bytecode;
  }
  return result;
}

function indexTree(
  root: ExecutorNode,
  nodeIndex: Map<string, ExecutorNode>,
  parentIndex: Map<string, ExecutorNode>,
  parent?: ExecutorNode,
): void {
  const stack: Array<[ExecutorNode, ExecutorNode | undefined]> = [
    [root, parent],
  ];
  while (stack.length > 0) {
    const [node, nodeParent] = stack.pop()!;
    nodeIndex.set(node.debugId, node);
    if (nodeParent) parentIndex.set(node.debugId, nodeParent);
    for (const child of node.children) stack.push([child, node]);
  }
}

function removeIndexedSubtree(
  root: ExecutorNode,
  nodeIndex: Map<string, ExecutorNode>,
  parentIndex: Map<string, ExecutorNode>,
): void {
  const stack = [root];
  while (stack.length > 0) {
    const node = stack.pop()!;
    nodeIndex.delete(node.debugId);
    parentIndex.delete(node.debugId);
    stack.push(...node.children);
  }
}

// Apply diffs to a client's DataModel
function applyDiffs(client: ExecutorClient, diffs: Diff[]): void {
  for (const diff of diffs) {
    switch (diff.type) {
      case "character": {
        const player = client.nodeIndex.get(diff.debugId);
        if (
          player?.className === "Player" &&
          typeof diff.characterDebugId === "string"
        )
          player.characterDebugId = diff.characterDebugId;
        break;
      }
      case "add": {
        if (client.nodeIndex.has(diff.info.debugId)) break;
        const parent = client.nodeIndex.get(diff.parentDebugId);
        if (parent) {
          parent.children.push(diff.info);
          indexTree(diff.info, client.nodeIndex, client.parentIndex, parent);
        }
        break;
      }
      case "remove": {
        const node = client.nodeIndex.get(diff.debugId);
        const parent = client.parentIndex.get(diff.debugId);
        if (node && parent) {
          parent.children = parent.children.filter((child) => child !== node);
          removeIndexedSubtree(node, client.nodeIndex, client.parentIndex);
        }
        break;
      }
      case "update": {
        const oldNode = client.nodeIndex.get(diff.debugId);
        const oldParent = client.parentIndex.get(diff.debugId);
        const newParent = diff.parentDebugId
          ? client.nodeIndex.get(diff.parentDebugId)
          : undefined;
        if (oldNode && oldParent) {
          oldParent.children = oldParent.children.filter(
            (child) => child !== oldNode,
          );
          removeIndexedSubtree(oldNode, client.nodeIndex, client.parentIndex);
        }
        if (newParent) {
          newParent.children.push(diff.info);
          indexTree(diff.info, client.nodeIndex, client.parentIndex, newParent);
        }
        break;
      }
    }
  }
}

// Decode incoming payload (supports LZ4 compressed or raw JSON)
function decodePayload(req: express.Request, maximumBytes: number): string {
  const body = req.body as Buffer;
  const encoding = req.headers["x-content-encoding"];

  if (encoding === "lz4") {
    const uncompressedSize = parseInt(
      req.headers["x-uncompressed-size"] as string,
      10,
    );
    if (!uncompressedSize || isNaN(uncompressedSize)) {
      throw new Error("Missing X-Uncompressed-Size header for LZ4 data");
    }
    if (uncompressedSize > maximumBytes) {
      throw new Error("Uncompressed executor payload exceeds configured limit");
    }
    return decompressLz4Block(body, uncompressedSize).toString("utf8");
  }

  return body.toString("utf8");
}

// Extract player info from the DataModel tree
function extractPlayerInfo(dataModel: ExecutorNode): {
  username?: string;
  userId?: number;
} {
  // Look for Players service -> LocalPlayer
  const players = dataModel.children.find((c) => c.className === "Players");
  if (!players) return {};

  // LocalPlayer is usually a child with className "Player"
  const localPlayer = players.children.find((c) => c.className === "Player");
  if (!localPlayer) return {};

  return {
    username: localPlayer.name,
    // userId would need to be sent in the payload — for now we use the name
  };
}

// Send the active client's DataModel to the LSP
function sendActiveTreeToLsp(): void {
  if (!executorLspClient) return;
  const activeClient = getActiveExecutorClient();
  if (!activeClient) return;
  const pluginTree = toPluginTree(activeClient.dataModel);
  executorLspClient.sendNotification("$/executor/full", {
    tree: pluginTree,
  });
}

// Generate a client ID from the request IP and connector session. Older
// connectors without a session header keep their previous IP-only identity.
function getClientId(req: express.Request): string {
  const ip = req.ip || req.socket.remoteAddress || "unknown";
  const session = req.header("x-roblox-lsp-session");
  return session && /^[0-9a-f-]{36}$/i.test(session) ? `${ip}:${session}` : ip;
}

function closeCommandWaiter(clientId: string): void {
  const waiter = commandWaiters.get(clientId);
  if (!waiter) return;
  clearTimeout(waiter.timeout);
  commandWaiters.delete(clientId);
  if (!waiter.response.headersSent) waiter.response.status(204).end();
}

function queueExpansion(
  client: ExecutorClient,
  debugId: string,
  depth: number,
  selector?: string,
) {
  const now = Date.now();
  for (const [key, timestamp] of client.pendingExpansions)
    if (now - timestamp > 30_000) client.pendingExpansions.delete(key);
  const key = selector ? `${debugId}\n${selector}` : debugId;
  const lastRequested = client.pendingExpansions.get(key);
  if (lastRequested && now - lastRequested < 10_000) return;
  client.pendingExpansions.set(key, now);

  const command: ExpandCommand = { type: "expand", debugId, depth, selector };
  const waiter = commandWaiters.get(client.id);
  if (waiter) {
    clearTimeout(waiter.timeout);
    commandWaiters.delete(client.id);
    waiter.response.json(command);
    return;
  }

  const queue = commandQueues.get(client.id) ?? [];
  queue.push(command);
  commandQueues.set(client.id, queue);
}

export interface ExecutorCallbacks {
  onConnected?: (client: ExecutorClient) => void;
  onDisconnected?: (clientId: string) => void;
  onActiveChanged?: (client: ExecutorClient | undefined) => void;
}

export const setDmReaderRelayInfo = (info?: {
  pid: number;
  username?: string;
  userId?: number;
}): void => {
  dmReaderRelayInfo = info;
  if (!info) {
    dmReaderRelayTree = undefined;
    dmReaderRelayTreeDirty = true;
  }
};

export const invalidateDmReaderRelayTree = (): void => {
  dmReaderRelayTreeDirty = true;
};

export const setRemoteRelayInfo = (info?: {
  url: string;
  connected: boolean;
  username?: string;
  userId?: number;
}): void => {
  remoteRelayInfo = info;
};

export const startExecutorServer = async (
  client: LanguageClient | undefined,
  context: vscode.ExtensionContext,
  callbacks?: ExecutorCallbacks,
  options?: { host?: string; configureFirewall?: boolean },
): Promise<void> => {
  if (!client) return;

  executorLspClient = client;
  _callbacks = callbacks;
  executorExpandDisposable?.dispose();
  executorExpandDisposable = client.onNotification(
    "$/executor/expand",
    (params: { debugId?: unknown; depth?: unknown; selector?: unknown }) => {
      const activeClient = getActiveExecutorClient();
      if (!activeClient || typeof params.debugId !== "string") return;
      const node = activeClient.nodeIndex.get(params.debugId);
      const selector =
        typeof params.selector === "string" ? params.selector : undefined;
      if (
        params.selector !== undefined &&
        (!selector || selector.length > 1024)
      )
        return;
      if (!node || (node.childrenComplete && !selector)) return;
      const requestedDepth =
        typeof params.depth === "number" ? Math.floor(params.depth) : 2;
      queueExpansion(
        activeClient,
        params.debugId,
        Math.min(4, Math.max(1, requestedDepth)),
        selector,
      );
    },
  );
  if (executorServer) {
    sendActiveTreeToLsp();
    return;
  }

  const config = vscode.workspace.getConfiguration("luau-lsp.dataModel");
  const port = config.get<number>("executorPort", 1373);
  const configuredMaximumRequestBodySizeMb = config.get<number>(
    "maximumRequestBodySizeMB",
    64,
  );
  const maximumRequestBodySizeMb = Math.min(
    1024,
    Math.max(
      1,
      Number.isFinite(configuredMaximumRequestBodySizeMb)
        ? configuredMaximumRequestBodySizeMb
        : 64,
    ),
  );
  const maximumRequestBodySizeBytes = maximumRequestBodySizeMb * 1024 * 1024;

  const app = express();
  app.use(
    express.raw({
      type: "*/*",
      limit: maximumRequestBodySizeBytes,
    }),
  );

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
      const payload = decodePayload(req, maximumRequestBodySizeBytes);
      const parsed = JSON.parse(payload);
      const clientId = getClientId(req);

      switch (parsed.type) {
        case "initialize": {
          closeCommandWaiter(clientId);
          commandQueues.delete(clientId);
          const playerInfo = extractPlayerInfo(parsed.datamodelInfo);
          const now = new Date();
          const ip = req.ip || req.socket.remoteAddress || "unknown";
          let replacesActiveSession = false;
          for (const [existingId, existingClient] of connectedClients) {
            replacesActiveSession ||=
              existingId !== clientId &&
              existingClient.ip === ip &&
              activeClientId === existingId;
          }
          const nodeIndex = new Map<string, ExecutorNode>();
          const parentIndex = new Map<string, ExecutorNode>();
          indexTree(parsed.datamodelInfo, nodeIndex, parentIndex);
          const executorClient: ExecutorClient = {
            id: clientId,
            dataModel: parsed.datamodelInfo,
            nodeIndex,
            parentIndex,
            pendingExpansions: new Map(),
            username: playerInfo.username,
            userId: playerInfo.userId,
            ip,
            connectedAt: now,
            lastSeen: now,
          };
          connectedClients.set(clientId, executorClient);

          // Auto-set as active if no active client
          if (
            replacesActiveSession ||
            !activeClientId ||
            !connectedClients.has(activeClientId)
          ) {
            activeClientId = clientId;
            sendActiveTreeToLsp();
            _callbacks?.onActiveChanged?.(getActiveExecutorClient());
          } else if (executorSelected && activeClientId === clientId) {
            // Re-init of the active client
            sendActiveTreeToLsp();
          }

          _callbacks?.onConnected?.(executorClient);
          break;
        }

        case "update": {
          const existingClient = connectedClients.get(clientId);
          if (existingClient && Array.isArray(parsed.diff)) {
            existingClient.lastSeen = new Date();
            applyDiffs(existingClient, parsed.diff);
            const expanded: string[] = Array.isArray(parsed.expanded)
              ? parsed.expanded.filter(
                  (debugId: unknown): debugId is string =>
                    typeof debugId === "string",
                )
              : [];
            for (const debugId of expanded) {
              const node = existingClient.nodeIndex.get(debugId);
              if (node) node.childrenComplete = true;
              existingClient.pendingExpansions.delete(debugId);
            }
            const playerInfo = extractPlayerInfo(existingClient.dataModel);
            existingClient.username = playerInfo.username;
            existingClient.userId = playerInfo.userId;
            if (executorSelected && activeClientId === clientId) {
              executorLspClient?.sendNotification("$/executor/update", {
                diffs: parsed.diff,
                expanded,
                complete: parsed.complete !== false,
              });
              if (expanded.length > 0) {
                setTimeout(() => {
                  const editor = vscode.window.activeTextEditor;
                  if (editor?.document.languageId === "luau") {
                    void vscode.commands.executeCommand(
                      "editor.action.triggerSuggest",
                    );
                  }
                }, 0);
              }
            }
          }
          break;
        }

        case "bytecode": {
          const existingClient = connectedClients.get(clientId);
          if (!existingClient) {
            res
              .status(409)
              .send("Client must initialize before sending bytecode");
            return;
          }
          if (!Array.isArray(parsed.modules)) {
            res.status(400).send("Invalid bytecode batch");
            return;
          }

          const modules: ExecutorBytecode[] = parsed.modules.filter(
            (module: unknown): module is ExecutorBytecode => {
              if (!module || typeof module !== "object") {
                return false;
              }
              const candidate = module as Partial<ExecutorBytecode>;
              return (
                typeof candidate.name === "string" &&
                typeof candidate.debugId === "string" &&
                typeof candidate.bytecode === "string" &&
                Array.isArray(candidate.path) &&
                candidate.path.every((part) => typeof part === "string")
              );
            },
          );
          if (modules.length !== parsed.modules.length) {
            res.status(400).send("Invalid bytecode batch");
            return;
          }

          existingClient.lastSeen = new Date();
          if (executorSelected && activeClientId === clientId) {
            executorLspClient?.sendNotification("$/executor/bytecode", {
              modules,
              complete: parsed.complete !== false,
            });
          }
          break;
        }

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

  app.get("/commands", (req, res) => {
    const clientId = getClientId(req);
    const client = connectedClients.get(clientId);
    if (!client) {
      res.status(409).send("Client must initialize before polling commands");
      return;
    }
    client.lastSeen = new Date();

    const queue = commandQueues.get(clientId);
    const command = queue?.shift();
    if (queue?.length === 0) commandQueues.delete(clientId);
    if (command) {
      res.json(command);
      return;
    }

    closeCommandWaiter(clientId);
    const timeout = setTimeout(() => {
      const waiter = commandWaiters.get(clientId);
      if (waiter?.response === res) {
        commandWaiters.delete(clientId);
        res.status(204).end();
      }
    }, 25_000);
    commandWaiters.set(clientId, { response: res, timeout });
    res.on("close", () => {
      const waiter = commandWaiters.get(clientId);
      if (waiter?.response === res) {
        clearTimeout(waiter.timeout);
        commandWaiters.delete(clientId);
      }
    });
  });

  // --- Disconnect endpoint ---
  // Called by the executor script when the player leaves the game
  app.post("/disconnect", (req, res) => {
    const clientId = getClientId(req);
    const wasConnected = connectedClients.has(clientId);
    if (wasConnected) {
      removeExecutorClient(clientId);
      executorLspClient?.info(
        `[Executor] Client ${clientId} disconnected (player left game)`,
      );
    }
    res.status(200).send("OK");
  });

  // --- Relay endpoints ---
  // Allows other VS Code instances to poll this extension for DataModel data

  app.get("/relay/data", async (_req, res) => {
    const activeClient = getActiveExecutorClient();
    if (activeClient) {
      res.json(toPluginTree(activeClient.dataModel));
      return;
    }
    if (!dmReaderRelayInfo || !executorLspClient) {
      res.status(204).send("No active client");
      return;
    }

    try {
      if (dmReaderRelayTreeDirty || !dmReaderRelayTree) {
        const tree = await executorLspClient.sendRequest<unknown>(
          "$/roblox/dataModelTree",
        );
        if (!tree || typeof tree !== "object") {
          res.status(204).send("No active DataModel");
          return;
        }
        dmReaderRelayTree = tree;
        dmReaderRelayTreeDirty = false;
      }
      res.json(dmReaderRelayTree);
    } catch (error) {
      console.error("Failed to read external tree for relay", error);
      res.status(503).send("External tree unavailable");
    }
  });

  app.get("/relay/info", (_req, res) => {
    const activeClient = getActiveExecutorClient();
    const relayInfo = activeClient ? undefined : dmReaderRelayInfo;
    const clients = Array.from(connectedClients.values()).map((c) => ({
      id: c.id,
      username: c.username,
      userId: c.userId,
      ip: c.ip,
      connectedAt: c.connectedAt.toISOString(),
      isActive: executorSelected && c.id === activeClientId,
    }));
    if (relayInfo) {
      clients.push({
        id: `external:${relayInfo.pid}`,
        username: relayInfo.username,
        userId: relayInfo.userId,
        ip: "localhost",
        connectedAt: new Date().toISOString(),
        isActive: true,
      });
    }
    if (remoteRelayInfo) {
      clients.push({
        id: `remote:${remoteRelayInfo.url}`,
        username: remoteRelayInfo.username,
        userId: remoteRelayInfo.userId,
        ip: remoteRelayInfo.url,
        connectedAt: new Date().toISOString(),
        isActive: true,
      });
    }
    res.json({
      connected:
        !!activeClient || !!relayInfo || remoteRelayInfo?.connected === true,
      username:
        activeClient?.username ||
        dmReaderRelayInfo?.username ||
        remoteRelayInfo?.username ||
        null,
      userId:
        activeClient?.userId ||
        dmReaderRelayInfo?.userId ||
        remoteRelayInfo?.userId ||
        null,
      pid: activeClient ? 0 : dmReaderRelayInfo?.pid || 0,
      clientCount: clients.length,
      clients,
      upstreamUrl: remoteRelayInfo?.url || null,
    });
  });

  // Start server with retry on port conflict
  const tryListen = (
    targetPort: number,
    retriesLeft: number,
  ): Promise<number> => {
    return new Promise((resolve, reject) => {
      const server = app
        .listen(targetPort, options?.host ?? "0.0.0.0")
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
    const actualPort = await tryListen(port, EXECUTOR_PORT_RANGE - 1);
    client.info(`Executor server started on port ${actualPort}`);
    // Open firewall for LAN/Tailscale access
    if (options?.configureFirewall !== false)
      ensureFirewallAllowed(actualPort, client);

    // Start heartbeat — remove stale clients every 30 seconds
    heartbeatInterval = setInterval(() => {
      const now = Date.now();
      for (const [clientId, ec] of connectedClients) {
        if (now - ec.lastSeen.getTime() > CLIENT_TIMEOUT_MS) {
          removeExecutorClient(clientId);
          executorLspClient?.info(
            `[Executor] Client ${clientId} (${ec.username || ec.ip}) timed out after ${Math.round(CLIENT_TIMEOUT_MS / 1000)}s`,
          );
        }
      }
    }, 30_000);
  } catch (err) {
    vscode.window.showErrorMessage(`Failed to start executor server: ${err}`);
  }
};

export const stopExecutorServer = (): void => {
  executorExpandDisposable?.dispose();
  executorExpandDisposable = undefined;
  if (heartbeatInterval) {
    clearInterval(heartbeatInterval);
    heartbeatInterval = undefined;
  }
  if (executorServer) {
    const addr = executorServer.address();
    const port = addr && typeof addr === "object" ? addr.port : undefined;
    executorServer.close();
    executorServer = undefined;
    // Clean up firewall rule
    if (port) removeFirewallRule(port);
  }
  if (getActiveExecutorClient()) {
    executorLspClient?.sendNotification("$/plugin/clear");
  }
  connectedClients.clear();
  for (const clientId of commandWaiters.keys()) closeCommandWaiter(clientId);
  commandQueues.clear();
  activeClientId = undefined;
  executorLspClient = undefined;
  setDmReaderRelayInfo();
  setRemoteRelayInfo();
};

export const isExecutorConnected = (): boolean => {
  return connectedClients.size > 0;
};

export const getConnectedExecutorClients = (): ExecutorClient[] => {
  return Array.from(connectedClients.values());
};

export const getActiveExecutorClient = (): ExecutorClient | undefined => {
  return executorSelected && activeClientId
    ? connectedClients.get(activeClientId)
    : undefined;
};

export const setExecutorSelected = (selected: boolean): void => {
  if (executorSelected === selected) return;
  executorSelected = selected;
  if (selected) sendActiveTreeToLsp();
  _callbacks?.onActiveChanged?.(getActiveExecutorClient());
};

export const setActiveExecutorClient = (
  clientId: string,
  lspClient?: LanguageClient,
): void => {
  if (!connectedClients.has(clientId)) return;
  activeClientId = clientId;
  executorSelected = true;
  if (lspClient) {
    executorLspClient = lspClient;
  }
  sendActiveTreeToLsp();
  const client = connectedClients.get(clientId);
  _callbacks?.onActiveChanged?.(client);
};

export const removeExecutorClient = (clientId: string): void => {
  if (!connectedClients.has(clientId)) return;
  closeCommandWaiter(clientId);
  commandQueues.delete(clientId);
  connectedClients.delete(clientId);
  if (activeClientId === clientId) {
    activeClientId = connectedClients.keys().next().value;
    if (!executorSelected) {
      _callbacks?.onDisconnected?.(clientId);
      return;
    }
    if (activeClientId) {
      sendActiveTreeToLsp();
    } else {
      executorLspClient?.sendNotification("$/plugin/clear");
    }
    _callbacks?.onActiveChanged?.(getActiveExecutorClient());
  }
  _callbacks?.onDisconnected?.(clientId);
};

export const getExecutorPort = (): number | undefined => {
  if (!executorServer) return undefined;
  const addr = executorServer.address();
  if (addr && typeof addr === "object") return addr.port;
  return undefined;
};

export const getOriginValidator = (): string => originValidator;

// --- Network helpers ---

export interface AvailableHost {
  label: string;
  description: string;
  host: string;
}

export const getAvailableHosts = (port: number): AvailableHost[] => {
  const hosts: AvailableHost[] = [
    {
      label: "$(globe) Localhost",
      description: `127.0.0.1:${port}`,
      host: `127.0.0.1:${port}`,
    },
  ];

  const interfaces = os.networkInterfaces();
  for (const [name, addrs] of Object.entries(interfaces)) {
    if (!addrs) continue;
    for (const addr of addrs) {
      if (addr.family === "IPv4" && !addr.internal) {
        if (addr.address.startsWith("100.")) {
          hosts.push({
            label: `$(cloud) Tailscale`,
            description: `${addr.address}:${port}`,
            host: `${addr.address}:${port}`,
          });
        } else {
          hosts.push({
            label: `$(broadcast) LAN (${name})`,
            description: `${addr.address}:${port}`,
            host: `${addr.address}:${port}`,
          });
        }
      }
    }
  }

  return hosts;
};

export const generateConnectorScript = (host: string): string => {
  const config = vscode.workspace.getConfiguration("luau-lsp.dataModel");
  const syncBytecode = config.get<boolean>("syncBytecode", true);
  return `loadstring(game:HttpGet("http://${host}/script"))({
    host = "${host}",
    syncBytecode = ${syncBytecode},
    initialHierarchyDepth = 2,
    lazyHierarchyDepth = 2,
})`;
};

// --- Firewall helpers ---

const FIREWALL_RULE_NAME = "Roblox Live LSP Relay";

const ensureFirewallAllowed = (port: number, client: LanguageClient): void => {
  if (process.platform === "win32") {
    // Add Windows Firewall inbound rule (TCP)
    const cmd = `netsh advfirewall firewall add rule name="${FIREWALL_RULE_NAME}" dir=in action=allow protocol=TCP localport=${port} profile=private,domain`;
    exec(cmd, (err, _stdout, stderr) => {
      if (err) {
        // Non-fatal — might need admin, log it
        client.info(
          `[Firewall] Could not add rule (may need admin): ${stderr || err.message}`,
        );
      } else {
        client.info(
          `[Firewall] Opened port ${port} for LAN/Tailscale (Windows Firewall)`,
        );
      }
    });
  } else if (process.platform === "darwin") {
    // macOS: add the running binary to the application firewall allowlist
    // This only matters if the user has the macOS firewall enabled
    const nodePath = process.execPath;
    const cmd = `/usr/libexec/ApplicationFirewall/socketfilterfw --add "${nodePath}" 2>/dev/null; /usr/libexec/ApplicationFirewall/socketfilterfw --unblockapp "${nodePath}" 2>/dev/null`;
    exec(cmd, (err) => {
      if (err) {
        client.info(
          `[Firewall] macOS firewall note: could not add exception (may need sudo). Port ${port} should work if firewall is off.`,
        );
      } else {
        client.info(`[Firewall] macOS firewall: allowed app for port ${port}`);
      }
    });
  }
  // Linux: no common firewall to manage automatically
};

const removeFirewallRule = (port: number): void => {
  if (process.platform === "win32") {
    exec(
      `netsh advfirewall firewall delete rule name="${FIREWALL_RULE_NAME}" protocol=TCP localport=${port}`,
      () => {
        // Best effort cleanup, ignore errors
      },
    );
  }
  // macOS/Linux: don't remove — the app-level exception is fine to keep
};
