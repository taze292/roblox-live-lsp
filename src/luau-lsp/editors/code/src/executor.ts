import * as vscode from "vscode";
import * as crypto from "crypto";
import express from "express";
import type { Server } from "http";
import * as path from "path";
import * as fs from "fs";
import * as os from "os";
import { exec } from "child_process";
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

// --- Multi-client state ---

export interface ExecutorClient {
  id: string;
  dataModel: ExecutorNode;
  username?: string;
  userId?: number;
  ip: string;
  connectedAt: Date;
  lastSeen: Date;
}

let executorServer: Server | undefined;
const connectedClients = new Map<string, ExecutorClient>();
let activeClientId: string | undefined;
const originValidator = crypto.randomUUID();
let executorStubsDir: string | undefined;
let heartbeatInterval: NodeJS.Timeout | undefined;

const CLIENT_TIMEOUT_MS = 60_000; // 1 minute without updates = stale

// Callbacks for UI updates
let _callbacks: ExecutorCallbacks | undefined;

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

// Apply diffs to a client's DataModel
function applyDiffs(dataModel: ExecutorNode, diffs: Diff[]): void {
  for (const diff of diffs) {
    switch (diff.type) {
      case "add": {
        const parent = findNode(dataModel, diff.parentDebugId);
        if (parent) parent.children.push(diff.info);
        break;
      }
      case "remove": {
        const parent = diff.parentDebugId
          ? findNode(dataModel, diff.parentDebugId)
          : findParentNode(dataModel, diff.debugId);
        if (parent) {
          parent.children = parent.children.filter((c) => c.debugId !== diff.debugId);
        }
        break;
      }
      case "update": {
        // Remove from old parent
        const oldParent = findParentNode(dataModel, diff.debugId);
        if (oldParent) {
          oldParent.children = oldParent.children.filter((c) => c.debugId !== diff.debugId);
        }
        // Add to new parent if not removed from DataModel
        if (diff.parentDebugId) {
          const newParent = findNode(dataModel, diff.parentDebugId);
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

// Extract player info from the DataModel tree
function extractPlayerInfo(dataModel: ExecutorNode): { username?: string; userId?: number } {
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
function sendActiveTreeToLsp(client: LanguageClient): void {
  const activeClient = activeClientId ? connectedClients.get(activeClientId) : undefined;
  if (!activeClient) return;
  const pluginTree = toPluginTree(activeClient.dataModel);
  client.sendNotification("$/executor/full", {
    tree: pluginTree,
    stubsDir: executorStubsDir ?? "",
  });
}

// Generate a client ID from the request IP
function getClientId(req: express.Request): string {
  const ip = req.ip || req.socket.remoteAddress || "unknown";
  return ip;
}

export interface ExecutorCallbacks {
  onConnected?: (client: ExecutorClient) => void;
  onDisconnected?: (clientId: string) => void;
  onActiveChanged?: (client: ExecutorClient | undefined) => void;
}

export const startExecutorServer = async (
  client: LanguageClient | undefined,
  context: vscode.ExtensionContext,
  callbacks?: ExecutorCallbacks,
): Promise<void> => {
  if (executorServer || !client) return;

  _callbacks = callbacks;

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
      const clientId = getClientId(req);

      switch (parsed.type) {
        case "initialize": {
          const playerInfo = extractPlayerInfo(parsed.datamodelInfo);
          const now = new Date();
          const executorClient: ExecutorClient = {
            id: clientId,
            dataModel: parsed.datamodelInfo,
            username: playerInfo.username,
            userId: playerInfo.userId,
            ip: req.ip || req.socket.remoteAddress || "unknown",
            connectedAt: now,
            lastSeen: now,
          };
          connectedClients.set(clientId, executorClient);

          // Auto-set as active if no active client
          if (!activeClientId || !connectedClients.has(activeClientId)) {
            activeClientId = clientId;
            sendActiveTreeToLsp(client);
            callbacks?.onActiveChanged?.(executorClient);
          } else if (activeClientId === clientId) {
            // Re-init of the active client
            sendActiveTreeToLsp(client);
          }

          callbacks?.onConnected?.(executorClient);
          break;
        }

        case "update": {
          const existingClient = connectedClients.get(clientId);
          if (existingClient && Array.isArray(parsed.diff)) {
            existingClient.lastSeen = new Date();
            applyDiffs(existingClient.dataModel, parsed.diff);
            if (activeClientId === clientId) {
              sendActiveTreeToLsp(client);
            }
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

  // --- Disconnect endpoint ---
  // Called by the executor script when the player leaves the game
  app.post("/disconnect", (req, res) => {
    const clientId = getClientId(req);
    const wasConnected = connectedClients.has(clientId);
    if (wasConnected) {
      connectedClients.delete(clientId);
      if (activeClientId === clientId) {
        const remaining = Array.from(connectedClients.keys());
        activeClientId = remaining.length > 0 ? remaining[0] : undefined;
        if (activeClientId && client) {
          sendActiveTreeToLsp(client);
        }
      }
      callbacks?.onDisconnected?.(clientId);
      client?.info(`[Executor] Client ${clientId} disconnected (player left game)`);
    }
    res.status(200).send("OK");
  });

  // --- Relay endpoints ---
  // Allows other VS Code instances to poll this extension for DataModel data

  app.get("/relay/data", (_req, res) => {
    const activeClient = activeClientId ? connectedClients.get(activeClientId) : undefined;
    if (!activeClient) {
      res.status(204).send("No active client");
      return;
    }
    const pluginTree = toPluginTree(activeClient.dataModel);
    res.json(pluginTree);
  });

  app.get("/relay/info", (_req, res) => {
    const activeClient = activeClientId ? connectedClients.get(activeClientId) : undefined;
    res.json({
      connected: !!activeClient,
      username: activeClient?.username || null,
      userId: activeClient?.userId || null,
      pid: 0, // executor doesn't have a PID
      clientCount: connectedClients.size,
      clients: Array.from(connectedClients.values()).map((c) => ({
        id: c.id,
        username: c.username,
        userId: c.userId,
        ip: c.ip,
        connectedAt: c.connectedAt.toISOString(),
        isActive: c.id === activeClientId,
      })),
    });
  });

  // Start server with retry on port conflict
  const tryListen = (targetPort: number, retriesLeft: number): Promise<number> => {
    return new Promise((resolve, reject) => {
      const server = app.listen(targetPort, "0.0.0.0")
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
    // Open firewall for LAN/Tailscale access
    ensureFirewallAllowed(actualPort, client);

    // Start heartbeat — remove stale clients every 30 seconds
    heartbeatInterval = setInterval(() => {
      const now = Date.now();
      for (const [clientId, ec] of connectedClients) {
        if (now - ec.lastSeen.getTime() > CLIENT_TIMEOUT_MS) {
          connectedClients.delete(clientId);
          client.info(`[Executor] Client ${clientId} (${ec.username || ec.ip}) timed out after ${Math.round(CLIENT_TIMEOUT_MS / 1000)}s`);
          if (activeClientId === clientId) {
            const remaining = Array.from(connectedClients.keys());
            activeClientId = remaining.length > 0 ? remaining[0] : undefined;
            if (activeClientId) {
              sendActiveTreeToLsp(client);
            }
          }
          callbacks?.onDisconnected?.(clientId);
        }
      }
    }, 30_000);
  } catch (err) {
    vscode.window.showErrorMessage(
      `Failed to start executor server: ${err}`,
    );
  }
};

export const stopExecutorServer = (): void => {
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
  connectedClients.clear();
  activeClientId = undefined;
  executorStubsDir = undefined;
};

export const isExecutorConnected = (): boolean => {
  return connectedClients.size > 0;
};

export const getConnectedExecutorClients = (): ExecutorClient[] => {
  return Array.from(connectedClients.values());
};

export const getActiveExecutorClient = (): ExecutorClient | undefined => {
  return activeClientId ? connectedClients.get(activeClientId) : undefined;
};

export const setActiveExecutorClient = (clientId: string, lspClient?: LanguageClient): void => {
  if (!connectedClients.has(clientId)) return;
  activeClientId = clientId;
  if (lspClient) {
    sendActiveTreeToLsp(lspClient);
  }
  const client = connectedClients.get(clientId);
  _callbacks?.onActiveChanged?.(client);
};

export const removeExecutorClient = (clientId: string): void => {
  connectedClients.delete(clientId);
  if (activeClientId === clientId) {
    // Switch to another client if available
    const remaining = Array.from(connectedClients.keys());
    activeClientId = remaining.length > 0 ? remaining[0] : undefined;
    _callbacks?.onDisconnected?.(clientId);
  }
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
    { label: "$(globe) Localhost", description: `127.0.0.1:${port}`, host: `127.0.0.1:${port}` },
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
  return `loadstring(game:HttpGet("http://${host}/script"))("${host}")`;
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
        client.info(`[Firewall] Could not add rule (may need admin): ${stderr || err.message}`);
      } else {
        client.info(`[Firewall] Opened port ${port} for LAN/Tailscale (Windows Firewall)`);
      }
    });
  } else if (process.platform === "darwin") {
    // macOS: add the running binary to the application firewall allowlist
    // This only matters if the user has the macOS firewall enabled
    const nodePath = process.execPath;
    const cmd = `/usr/libexec/ApplicationFirewall/socketfilterfw --add "${nodePath}" 2>/dev/null; /usr/libexec/ApplicationFirewall/socketfilterfw --unblockapp "${nodePath}" 2>/dev/null`;
    exec(cmd, (err) => {
      if (err) {
        client.info(`[Firewall] macOS firewall note: could not add exception (may need sudo). Port ${port} should work if firewall is off.`);
      } else {
        client.info(`[Firewall] macOS firewall: allowed app for port ${port}`);
      }
    });
  }
  // Linux: no common firewall to manage automatically
};

const removeFirewallRule = (port: number): void => {
  if (process.platform === "win32") {
    exec(`netsh advfirewall firewall delete rule name="${FIREWALL_RULE_NAME}" protocol=TCP localport=${port}`, () => {
      // Best effort cleanup, ignore errors
    });
  }
  // macOS/Linux: don't remove — the app-level exception is fine to keep
};
