import * as vscode from "vscode";
import { LanguageClient, State } from "vscode-languageclient/node";
import { spawn, ChildProcess } from "node:child_process";
import { promises as fs } from "node:fs";
import * as path from "node:path";
import * as net from "node:net";
import { randomUUID } from "node:crypto";
import { setTimeout as delay } from "node:timers/promises";
import { fetch } from "undici";

export type ModuleSourceProvider =
  | "stub"
  | "luacid"
  | "luaexpert"
  | "fission"
  | "shiny";
type LocalProvider = "fission" | "shiny";
type ModuleSourceRequest = { id: number; uri: string; bytecode: string };
const secretKey = "luau-lsp.luacid.apiKey";

export function localDecompilerAsset(
  provider: LocalProvider,
  platform = process.platform,
  arch = process.arch,
) {
  const target = `${platform}-${arch}`;
  const assets: Record<LocalProvider, Record<string, string>> = {
    fission: {
      ["win32-x64"]: "fission-server-windows-x86_64.exe",
      ["linux-x64"]: "fission-server-linux-x86_64",
      ["darwin-arm64"]: "fission-server-macos-arm64",
      ["darwin-x64"]: "fission-server-macos-x86_64",
    },
    shiny: {
      ["win32-x64"]: "medal-x86_64.exe",
      ["linux-x64"]: "medal-x86_64-linux-musl",
      ["darwin-arm64"]: "medal-aarch64-macos",
      ["darwin-x64"]: "medal-x86_64-macos",
    },
  };
  const name = assets[provider][target];
  if (!name) {
    throw new Error(`${provider} has no release for ${target}`);
  }
  const repo =
    provider === "fission"
      ? "SecondNewtonLaw/Fission"
      : "ActualMasterOogway/shiny";
  return {
    name,
    url: `https://github.com/${repo}/releases/latest/download/${name}`,
  };
}

export async function decompileModule(
  provider: Exclude<ModuleSourceProvider, "stub">,
  bytecode: string,
  signal: AbortSignal,
  endpoint?: string,
  apiKey?: string,
): Promise<string> {
  const url =
    endpoint ||
    (provider === "luacid"
      ? "https://api.luacid.dev/decompile?type_annotations=useful"
      : provider === "luaexpert"
        ? "https://api.lua.expert/decompile"
        : "");
  if (!/^https?:\/\//i.test(url)) {
    throw new Error("A valid HTTP decompiler endpoint is required");
  }
  const headers: Record<string, string> = {
    ["Content-Type"]:
      provider === "luaexpert" ? "application/json" : "text/plain",
  };
  if (provider === "luacid" && apiKey) {
    headers.Authorization = `Bearer ${apiKey}`;
  }
  const response = await fetch(url, {
    method: "POST",
    headers,
    signal,
    body:
      provider === "luaexpert"
        ? JSON.stringify({ script: bytecode })
        : bytecode,
  });
  if (!response.ok) {
    throw new Error(`${provider} returned HTTP ${response.status}`);
  }
  const source = await response.text();
  if (!source.trim() || source.length > 16 * 1024 * 1024) {
    throw new Error(`${provider} returned invalid source`);
  }
  return source;
}

export function registerModuleSources(
  context: vscode.ExtensionContext,
  client: LanguageClient,
): vscode.Disposable[] {
  const processes = new Map<LocalProvider, ChildProcess>();
  const endpoints = new Map<LocalProvider, Promise<string>>();
  let controller = new AbortController();
  let generation = 0;
  let queue = Promise.resolve();
  let nextLuacidRequest = 0;
  let warned = false;

  const stop = () => {
    controller.abort();
    for (const child of processes.values()) {
      child.kill();
    }
    processes.clear();
    endpoints.clear();
  };

  const localEndpoint = (
    provider: LocalProvider,
    signal: AbortSignal,
  ): Promise<string> => {
    const configured = vscode.workspace
      .getConfiguration("luau-lsp.bytecode")
      .get<string>(`${provider}.endpoint`, "")
      .trim();
    if (configured) {
      return Promise.resolve(configured);
    }
    const existing = endpoints.get(provider);
    if (existing) {
      return existing;
    }
    signal.throwIfAborted();
    const parentSignal = signal;
    const startup = new AbortController();
    const cancel = () => startup.abort();
    parentSignal.addEventListener("abort", cancel, { once: true });
    signal = startup.signal;
    const timeout = setTimeout(cancel, 120000);
    const starting = (async () => {
      const asset = localDecompilerAsset(provider);
      const directory = path.join(
        context.globalStorageUri.fsPath,
        "decompilers",
        provider,
      );
      const binary = path.join(directory, asset.name);
      await fs.mkdir(directory, { recursive: true });
      if (!(await fs.stat(binary).catch(() => undefined))) {
        const response = await fetch(asset.url, { signal });
        if (!response.ok) {
          throw new Error(
            `Download failed for ${provider}: HTTP ${response.status}`,
          );
        }
        const download = `${binary}.${randomUUID()}.download`;
        try {
          await fs.writeFile(
            download,
            Buffer.from(await response.arrayBuffer()),
            { mode: 0o755 },
          );
          signal.throwIfAborted();
          await fs.rename(download, binary);
        } finally {
          await fs.rm(download, { force: true });
        }
      }
      signal.throwIfAborted();
      const port = await new Promise<number>((resolve, reject) => {
        const server = net.createServer();
        server.once("error", reject);
        server.listen(0, "127.0.0.1", () => {
          const assigned = (server.address() as net.AddressInfo).port;
          server.close((error) => (error ? reject(error) : resolve(assigned)));
        });
      });
      signal.throwIfAborted();
      const child = spawn(
        binary,
        provider === "shiny"
          ? ["serve", "--port", String(port)]
          : ["--port", String(port)],
        {
          cwd: directory,
          windowsHide: true,
          stdio: "ignore",
        },
      );
      processes.set(provider, child);
      let startupError: Error | undefined;
      child.once("error", (error) => {
        startupError = error;
      });
      child.once("exit", () => {
        if (processes.get(provider) === child) {
          endpoints.delete(provider);
          processes.delete(provider);
        }
      });
      const endpoint = `http://127.0.0.1:${port}/luau/decompile`;
      try {
        for (let attempt = 0; attempt < 100; attempt++) {
          signal.throwIfAborted();
          if (startupError) {
            throw startupError;
          }
          if (child.exitCode !== null || child.signalCode !== null) {
            throw new Error(`${provider} exited during startup`);
          }
          try {
            const response = await fetch(`http://127.0.0.1:${port}/`, {
              signal: AbortSignal.timeout(1000),
            });
            await response.body?.cancel();
            return endpoint;
          } catch {
            await delay(100, undefined, { signal });
          }
        }
        throw new Error(`${provider} did not start within 10 seconds`);
      } catch (error) {
        child.kill();
        throw error;
      }
    })()
      .catch((error) => {
        if (endpoints.get(provider) === starting) {
          endpoints.delete(provider);
        }
        throw error;
      })
      .finally(() => {
        clearTimeout(timeout);
        parentSignal.removeEventListener("abort", cancel);
      });
    endpoints.set(provider, starting);
    return starting;
  };

  const configure = () => {
    generation++;
    stop();
    controller = new AbortController();
    queue = Promise.resolve();
    warned = false;
    if (client.state === State.Running) {
      const provider = vscode.workspace
        .getConfiguration("luau-lsp.bytecode")
        .get<ModuleSourceProvider>("provider", "stub");
      void client.sendNotification("$/roblox/moduleSourceProvider", {
        enabled: provider !== "stub",
      });
    }
  };

  return [
    client.onDidChangeState(({ newState }) => {
      if (newState === State.Running) {
        configure();
      }
    }),
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration("luau-lsp.bytecode")) {
        configure();
      }
    }),
    client.onNotification(
      "$/roblox/decompileModule",
      (request: ModuleSourceRequest) => {
        const provider = vscode.workspace
          .getConfiguration("luau-lsp.bytecode")
          .get<ModuleSourceProvider>("provider", "stub");
        if (provider === "stub" || !vscode.workspace.isTrusted) {
          return;
        }
        const current = generation;
        const signal = controller.signal;
        queue = queue
          .then(async () => {
            if (current !== generation) {
              return;
            }
            if (provider === "luacid") {
              await delay(
                Math.max(0, nextLuacidRequest - Date.now()),
                undefined,
                { signal },
              );
              nextLuacidRequest = Date.now() + 1000;
            }
            const endpoint =
              provider === "fission" || provider === "shiny"
                ? await localEndpoint(provider, signal)
                : undefined;
            const job = new AbortController();
            const cancel = () => job.abort();
            signal.addEventListener("abort", cancel, { once: true });
            const timeout = setTimeout(cancel, 30000);
            try {
              signal.throwIfAborted();
              const source = await decompileModule(
                provider,
                request.bytecode,
                job.signal,
                endpoint,
                provider === "luacid"
                  ? await context.secrets.get(secretKey)
                  : undefined,
              );
              if (current === generation) {
                await client.sendNotification("$/roblox/moduleSource", {
                  id: request.id,
                  uri: request.uri,
                  source,
                });
              }
            } finally {
              clearTimeout(timeout);
              signal.removeEventListener("abort", cancel);
            }
          })
          .catch((error) => {
            if (current !== generation) {
              return;
            }
            client.warn(
              `Module decompilation failed (${provider}): ${String(error)}`,
            );
            if (!warned) {
              warned = true;
              void vscode.window.showWarningMessage(
                `${provider} decompilation failed; using generated stubs. ${String(error)}`,
              );
            }
          });
      },
    ),
    vscode.commands.registerCommand("luau-lsp.setLuacidApiKey", async () => {
      const key = await vscode.window.showInputBox({
        title: "Luacid API key",
        password: true,
        prompt: "Leave empty to use Luacid's keyless tier",
      });
      if (key === undefined) {
        return;
      }
      if (key.trim()) {
        await context.secrets.store(secretKey, key.trim());
      } else {
        await context.secrets.delete(secretKey);
      }
      configure();
    }),
    new vscode.Disposable(() => {
      generation++;
      stop();
    }),
  ];
}
