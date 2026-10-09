import * as vscode from "vscode";
import * as path from "path";
import * as os from "os";
import * as fs from "fs";
import { Server } from "http";
import express, { ErrorRequestHandler } from "express";
import { format as bytesFormat } from "bytes";
import { fetch } from "undici";
import { spawn, exec } from "child_process";
import { LanguageClient } from "vscode-languageclient/node";
import { AddArgCallback, PlatformContext } from "./extension";

import * as utils from "./utils";
import {
  startExecutorServer,
  stopExecutorServer,
  getExecutorPort,
  getOriginValidator,
  isExecutorConnected,
  getConnectedExecutorClients,
  getActiveExecutorClient,
  setActiveExecutorClient,
  setExecutorSelected,
  getAvailableHosts,
  generateConnectorScript,
  invalidateDmReaderRelayTree,
  setDmReaderRelayInfo,
  setRemoteRelayInfo,
} from "./executor";
import type { ExecutorClient } from "./executor";
import {
  discoverOtherCursorLspInstances,
  OtherCursorLspInstance,
} from "./localLspDiscovery";

let pluginServer: Server | undefined = undefined;
let remotePollerInterval: NodeJS.Timeout | undefined;
let remotePollerGeneration = 0;
let activeRemoteUrl: string | undefined;
let extensionContext: vscode.ExtensionContext | undefined = undefined;
interface RobloxProcess {
  pid: number;
  name: string;
  title: string;
  userId?: number;
  versionHash?: string;
  dataModelFound?: boolean;
}

let activePid: number | undefined = undefined;
let manualPid: number | undefined;
let activeCustomVersionHash: string | undefined = undefined;
let pidStatusBarItem: vscode.StatusBarItem | undefined = undefined;
let autoDetectMode: boolean = vscode.workspace
  .getConfiguration("luau-lsp.dataModel")
  .get<boolean>("autoDetect", false);

const getPlayerAvatarUrl = async (
  userId: number,
): Promise<string | undefined> => {
  if (userId <= 0) return undefined;
  try {
    const url = `https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds=${userId}&size=48x48&format=Png&isCircular=true`;
    const res = await fetch(url);
    const data: any = await res.json();
    if (
      data &&
      data.data &&
      data.data[0] &&
      data.data[0].state === "Completed"
    ) {
      return data.data[0].imageUrl;
    }
  } catch (e) {
    // Ignore error
  }
  return undefined;
};

let _pickerLog: ((msg: string) => void) | undefined;

const getRobloxProcesses = (): Promise<RobloxProcess[]> => {
  const log = _pickerLog ?? console.log;
  return new Promise((resolve) => {
    if (process.platform !== "win32") {
      log("[Picker] Not Windows, skipping process scan");
      resolve([]);
      return;
    }

    // Use PowerShell to enumerate Roblox processes
    const psCmd = `powershell -NoProfile -Command "Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Select-Object Id,ProcessName,MainWindowTitle | ConvertTo-Json"`;
    log(`[Picker] Scanning for Roblox processes via PowerShell`);
    exec(psCmd, (err, stdout, stderr) => {
      if (err) {
        log(`[Picker] PowerShell error: ${err.message}`);
        resolve([]);
        return;
      }
      if (!stdout || stdout.trim() === "") {
        log(`[Picker] No Roblox processes found`);
        resolve([]);
        return;
      }
      log(`[Picker] PowerShell stdout: ${stdout.trim().substring(0, 500)}`);
      try {
        const parsed = JSON.parse(stdout.trim());
        // PowerShell returns a single object if only one process, array if multiple
        const list = Array.isArray(parsed) ? parsed : [parsed];
        log(`[Picker] Found ${list.length} Roblox processes`);
        const processes: RobloxProcess[] = list.map((item: any) => {
          const pid = item.Id;
          const isAttached = pid === activePid;
          return {
            pid,
            name:
              isAttached && activeUsername ? activeUsername : "Roblox Client",
            title: isAttached
              ? "$(link) Currently attached via external provider"
              : "Click to attach external provider",
            userId: isAttached && activeUserId ? activeUserId : 0,
            versionHash: "",
            dataModelFound: true,
          };
        });
        resolve(processes);
      } catch (e) {
        log(`[Picker] JSON parse error: ${e}`);
        resolve([]);
      }
    });
  });
};

const usernameCache = new Map<number, string>();

const getRobloxUsername = async (
  userId: number,
): Promise<string | undefined> => {
  if (userId <= 0) return undefined;
  if (usernameCache.has(userId)) {
    return usernameCache.get(userId);
  }
  try {
    const res = await fetch(`https://users.roblox.com/v1/users/${userId}`);
    if (res.ok) {
      const data: any = await res.json();
      if (data && (data.name || data.displayName)) {
        const username = data.name || data.displayName;
        usernameCache.set(userId, username);
        return username;
      }
    }
  } catch (e) {
    // Ignore error
  }
  return undefined;
};

const avatarFileCache = new Map<number, string>();

const getLocalAvatarFilePath = async (
  userId: number,
): Promise<string | undefined> => {
  if (userId <= 0) return undefined;
  if (avatarFileCache.has(userId)) {
    return avatarFileCache.get(userId);
  }
  const headshotUrl = await getPlayerAvatarUrl(userId);
  if (!headshotUrl) return undefined;

  try {
    const res = await fetch(headshotUrl);
    if (!res.ok) return undefined;
    const arrayBuffer = await res.arrayBuffer();
    const buffer = Buffer.from(arrayBuffer);

    const tempAvatarPath = path.join(
      process.env.TEMP || process.env.TMP || os.tmpdir(),
      `roblox-avatar-${userId}.png`,
    );
    fs.writeFileSync(tempAvatarPath, buffer);
    avatarFileCache.set(userId, tempAvatarPath);
    return tempAvatarPath;
  } catch (e) {
    return undefined;
  }
};

let activeUserId: number | undefined = undefined;
let activeUsername: string | undefined = undefined;
let isInitialSyncDone: boolean = false;
let isSyncing: boolean = false;

const updatePidStatusBar = async () => {
  if (!pidStatusBarItem) {
    pidStatusBarItem = vscode.window.createStatusBarItem(
      vscode.StatusBarAlignment.Left,
      10,
    );
    pidStatusBarItem.command = "luau-lsp.selectRobloxPid";
  }

  const executorClient =
    activePid === undefined && !activeRemoteUrl
      ? getActiveExecutorClient()
      : undefined;
  const hasActiveClient =
    executorClient !== undefined ||
    activePid !== undefined ||
    activeUsername !== undefined ||
    (activeRemoteUrl !== undefined && isInitialSyncDone);
  const displayName = executorClient
    ? executorClient.username
      ? `${executorClient.username} (Executor)`
      : "Executor"
    : activeUsername ||
      (activePid !== undefined ? `Roblox (${activePid})` : "Roblox");
  const userId = executorClient ? executorClient.userId : activeUserId;

  const avatarPath = userId ? avatarFileCache.get(userId) : undefined;

  const tooltipMarkdown = new vscode.MarkdownString();
  tooltipMarkdown.isTrusted = true;
  tooltipMarkdown.supportHtml = true;

  if (!hasActiveClient) {
    if (process.platform === "win32") {
      pidStatusBarItem.text = autoDetectMode
        ? "$(search~spin) Roblox Live LSP - Auto Detect"
        : "$(debug-disconnect) Roblox Live LSP - Select a process";
      pidStatusBarItem.tooltip =
        "Click to select a specific Roblox process for autocompletion.";
    } else {
      pidStatusBarItem.text =
        "$(plug) Roblox Live LSP - Waiting for connection";
      pidStatusBarItem.tooltip = "Click to connect via Executor or Remote LSP.";
    }
    pidStatusBarItem.backgroundColor = undefined;
  } else if (!executorClient && (isSyncing || !isInitialSyncDone)) {
    pidStatusBarItem.text = `$(sync~spin) Roblox Live LSP - ${displayName}`;
    if (avatarPath && fs.existsSync(avatarPath)) {
      tooltipMarkdown.appendMarkdown(
        `![Avatar](${vscode.Uri.file(avatarPath).toString()})\n\n`,
      );
    }
    tooltipMarkdown.appendMarkdown(
      `**Roblox Live LSP — Syncing DataModel**\n\n`,
    );
    tooltipMarkdown.appendMarkdown(`- **Player:** ${displayName}\n`);
    if (activePid !== undefined)
      tooltipMarkdown.appendMarkdown(`- **PID:** ${activePid}\n`);
    tooltipMarkdown.appendMarkdown(`\n*Initializing DataModel...*`);
    pidStatusBarItem.tooltip = tooltipMarkdown;
    pidStatusBarItem.backgroundColor = new vscode.ThemeColor(
      "statusBarItem.warningBackground",
    );
  } else {
    pidStatusBarItem.text = `$(link) Roblox Live LSP - ${displayName}`;
    if (avatarPath && fs.existsSync(avatarPath)) {
      tooltipMarkdown.appendMarkdown(
        `![Avatar](${vscode.Uri.file(avatarPath).toString()})\n\n`,
      );
    }
    tooltipMarkdown.appendMarkdown(`**Roblox Live LSP — Active & Synced**\n\n`);
    tooltipMarkdown.appendMarkdown(`- **Player:** ${displayName}\n`);
    if (activePid !== undefined && activePid !== 0)
      tooltipMarkdown.appendMarkdown(`- **PID:** ${activePid}\n`);
    if (activeRemoteUrl)
      tooltipMarkdown.appendMarkdown(`- **Remote:** ${activeRemoteUrl}\n`);
    tooltipMarkdown.appendMarkdown(`\n*Click to change attached client.*`);
    pidStatusBarItem.tooltip = tooltipMarkdown;
    pidStatusBarItem.backgroundColor = undefined;
  }
  pidStatusBarItem.show();
  if (userId && userId > 0 && !avatarPath) {
    const downloadedAvatar = await getLocalAvatarFilePath(userId);
    if (downloadedAvatar && pidStatusBarItem) {
      void updatePidStatusBar();
    }
  }
};

const checkShowPidStatusBar = () => {
  const dmConfig = vscode.workspace.getConfiguration("luau-lsp.dataModel");
  let provider = dmConfig.get<string>("provider", "auto");
  if (provider === "auto") {
    provider = process.platform === "win32" ? "external" : "executor";
  }
  if (provider !== "none") {
    updatePidStatusBar();
  } else {
    if (pidStatusBarItem) {
      pidStatusBarItem.hide();
    }
  }
};

const getStudioPluginValue = <T>(key: string, defaultValue: T): T => {
  const newInspect = vscode.workspace
    .getConfiguration("luau-lsp.studioPlugin")
    .inspect<T>(key);
  if (
    newInspect?.globalValue !== undefined ||
    newInspect?.workspaceValue !== undefined ||
    newInspect?.workspaceFolderValue !== undefined
  ) {
    return (
      newInspect.workspaceFolderValue ??
      newInspect.workspaceValue ??
      newInspect.globalValue ??
      defaultValue
    );
  }
  return (
    vscode.workspace.getConfiguration("luau-lsp.plugin").get<T>(key) ??
    defaultValue
  );
};

const getFilePattern = (): string => {
  const analyzeLua = vscode.workspace
    .getConfiguration("luau-lsp")
    .get<boolean>("analyzeLuaFiles", true);
  return analyzeLua ? "**/*.{lua,luau}" : "**/*.luau";
};

const API_DOCS = "https://luau-lsp.pages.dev/api-docs/en-us.json";
const LUAU_API_DOCS = "https://luau-lsp.pages.dev/api-docs/luau-en-us.json";
const STUDIO_PLUGIN_URL =
  "https://www.roblox.com/library/10913122509/Luau-Language-Server-Companion";

const setupStudioPlugin = async (client: LanguageClient | undefined) => {
  // Enable the plugin server
  await vscode.workspace
    .getConfiguration("luau-lsp.studioPlugin")
    .update("enabled", true);
  startPluginServer(client);
  // Open the studio plugin in the browser for the user to install
  vscode.env.openExternal(vscode.Uri.parse(STUDIO_PLUGIN_URL));
};

const TYPEDEF_PROVIDERS: Record<
  string,
  { baseUrl: string; pathPattern: (securityLevel: string) => string }
> = {
  "roblox-live-lsp": {
    baseUrl: "https://roblox-live-lsp.pages.dev",
    pathPattern: (securityLevel) => `/globalTypes.${securityLevel}.d.luau`,
  },
  "luau-lsp": {
    baseUrl: "https://luau-lsp.pages.dev",
    pathPattern: (securityLevel) =>
      `/type-definitions/globalTypes.${securityLevel}.d.luau`,
  },
};

const getTypedefProvider = () => {
  const provider =
    vscode.workspace
      .getConfiguration("luau-lsp.types")
      .get<string>("typedefProvider") ?? "roblox-live-lsp";
  return TYPEDEF_PROVIDERS[provider] ?? TYPEDEF_PROVIDERS["roblox-live-lsp"];
};

const globalTypesEndpointForSecurityLevel = (securityLevel: string) => {
  const provider = getTypedefProvider();
  return `${provider.baseUrl}${provider.pathPattern(securityLevel)}`;
};

const globalTypesUri = (
  context: vscode.ExtensionContext,
  securityLevel: string,
  mode: "Prod" | "Debug",
) => {
  if (mode === "Prod") {
    return vscode.Uri.joinPath(
      context.globalStorageUri,
      `globalTypes.${securityLevel}.d.luau`,
    );
  } else {
    return vscode.Uri.joinPath(
      context.extensionUri,
      "..",
      "..",
      `scripts/globalTypes.${securityLevel}.d.luau`,
    );
  }
};

const apiDocsUri = (context: vscode.ExtensionContext) => {
  return vscode.Uri.joinPath(context.globalStorageUri, "api-docs.json");
};

const luauApiDocsUri = (context: vscode.ExtensionContext) => {
  return vscode.Uri.joinPath(context.globalStorageUri, "luau-api-docs.json");
};

const getRojoProjectFile = async (
  workspaceFolder: vscode.WorkspaceFolder,
  config: vscode.WorkspaceConfiguration,
  client: LanguageClient | undefined,
) => {
  let projectFile =
    config.get<string>("rojoProjectFile") ?? "default.project.json";
  const projectFileUri = utils.resolveUri(workspaceFolder.uri, projectFile);

  if (await utils.exists(projectFileUri)) {
    return projectFile;
  }

  // Search if there is a *.project.json file present in this workspace.
  const foundProjectFiles = await vscode.workspace.findFiles(
    new vscode.RelativePattern(workspaceFolder.uri, "*.project.json"),
  );

  if (foundProjectFiles.length === 0) {
    // Don't warn if a DataModel provider is configured (external/executor/remote handle DataModel without Rojo)
    const dmProvider = vscode.workspace
      .getConfiguration("luau-lsp.dataModel", workspaceFolder)
      .get<string>("provider", "");
    if (dmProvider && dmProvider !== "" && dmProvider !== "none") {
      return undefined;
    }

    // If the plugin is not enabled, provide a one-click setup button
    let options: string[] = [];
    if (!getStudioPluginValue("enabled", false)) {
      options.push("Setup Plugin");
    }
    options.push("Configure Settings");
    vscode.window
      .showWarningMessage(
        `Unable to find project file ${projectFile} for Rojo sourcemap generation. Configure a file in settings, or use the Studio Plugin for DataModel info instead`,
        ...options,
      )
      .then((value) => {
        if (value === "Setup Plugin") {
          setupStudioPlugin(client);
        } else if (value === "Configure Settings") {
          vscode.commands.executeCommand(
            "workbench.action.openWorkspaceSettings",
            "luau-lsp.sourcemap",
          );
        }
      });
    return undefined;
  } else if (foundProjectFiles.length === 1) {
    const fileName = utils.basenameUri(foundProjectFiles[0]);
    const option = await vscode.window.showWarningMessage(
      `Unable to find project file ${projectFile} for Rojo sourcemap generation. We found ${fileName} available`,
      `Set project file to ${fileName}`,
      "Cancel",
    );

    if (option === `Set project file to ${fileName}`) {
      config.update("rojoProjectFile", fileName);
      return fileName;
    } else {
      return undefined;
    }
  } else {
    const option = await vscode.window.showWarningMessage(
      `Unable to find project file ${projectFile} for Rojo sourcemap generation. We found ${foundProjectFiles.length} files available`,
      "Select project file",
      "Cancel",
    );
    if (option === "Select project file") {
      const files = foundProjectFiles.map((file) => utils.basenameUri(file));
      const selectedFile = await vscode.window.showQuickPick(files);
      if (selectedFile) {
        config.update("rojoProjectFile", selectedFile);
        selectedFile;
      } else {
        return undefined;
      }
    } else {
      return undefined;
    }
  }

  return undefined;
};

const sourcemapDisposables: Map<
  vscode.WorkspaceFolder,
  Array<vscode.Disposable>
> = new Map();

const addSourcemapDisposable = (
  workspaceFolder: vscode.WorkspaceFolder,
  disposable: vscode.Disposable,
) => {
  if (!sourcemapDisposables.get(workspaceFolder)) {
    sourcemapDisposables.set(workspaceFolder, []);
  }
  sourcemapDisposables.get(workspaceFolder)!.push(disposable);
};

const cleanupSourcemapDisposables = async (
  workspaceFolder: vscode.WorkspaceFolder,
) => {
  const disposables = sourcemapDisposables.get(workspaceFolder);
  if (disposables) {
    for (const disposable of disposables) {
      disposable.dispose();
    }
  }
  sourcemapDisposables.delete(workspaceFolder);
};

const startSourcemapGeneration = async (
  client: LanguageClient | undefined,
  workspaceFolder: vscode.WorkspaceFolder,
) => {
  await cleanupSourcemapDisposables(workspaceFolder);

  const config = vscode.workspace.getConfiguration(
    "luau-lsp.sourcemap",
    workspaceFolder,
  );

  if (!config.get<boolean>("enabled") || !config.get<boolean>("autogenerate")) {
    return;
  }

  const customGeneratorCommand = config.get<string>("generatorCommand");
  const useVSCodeWatcher = config.get<boolean>("useVSCodeWatcher") ?? false;

  const loggingFunc = client ? client.info.bind(client) : console.log;
  const folderName = workspaceFolder ? workspaceFolder.name : "No Workspace";
  const folderUriStr = workspaceFolder
    ? workspaceFolder.uri.toString(true)
    : "none";

  loggingFunc(
    `Starting sourcemap generation for ${folderName} (${folderUriStr})`,
  );

  const cwd = workspaceFolder ? workspaceFolder.uri.fsPath : process.cwd();

  const spawnChildProcess = async () => {
    loggingFunc(
      `Spawning sourcemap generator for ${folderName} (${folderUriStr})`,
    );

    // Rojo / custom generator path — external provider logic lives in startDataModelProvider
    let childProcess;
    if (customGeneratorCommand && customGeneratorCommand.trim() !== "") {
      // TODO: should we support shell execution here?
      // It allows us to delegate to the shell for argument parsing
      // but it causes issues when VSCode shuts down, leaving a zombie process
      childProcess = spawn(customGeneratorCommand, {
        cwd,
        shell: true,
      });
    } else {
      // Check if the project file exists
      const projectFile = await getRojoProjectFile(
        workspaceFolder,
        config,
        client,
      );
      if (!projectFile) {
        return;
      }
      const rojoPath = config.get<string>("rojoPath") ?? "rojo";
      const sourcemapFileName =
        config.get<string>("sourcemapFile") ?? "sourcemap.json";
      const args = ["sourcemap", projectFile, "--output", sourcemapFileName];

      if (config.get<boolean>("includeNonScripts")) {
        args.push("--include-non-scripts");
      }

      if (!useVSCodeWatcher) {
        args.push("--watch");
      }

      childProcess = spawn(rojoPath, args, { cwd });
    }
    let stderr = "";
    childProcess.stderr.on("data", (data) => {
      stderr += data;
    });

    childProcess.on("error", (err) => {
      stderr += err.message;
    });

    childProcess.on("close", (code, signal) => {
      if (childProcess.killed) {
        return;
      }
      if (code !== 0) {
        let output = `Failed to update sourcemap for ${workspaceFolder ? workspaceFolder.name : "no workspace"}: `;
        let options = ["Retry"];

        if (customGeneratorCommand) {
          output += stderr;
          if (stderr === "") {
            output += "<no output>";
          }
          options.push("Configure Settings");
        } else {
          if (
            stderr.includes("Found argument 'sourcemap' which wasn't expected")
          ) {
            output +=
              "Your Rojo version doesn't have sourcemap support. Upgrade to Rojo v7.3.0+";
          } else if (
            stderr.includes("Found argument '--watch' which wasn't expected")
          ) {
            output +=
              "Your Rojo version doesn't have sourcemap watching support. Upgrade to Rojo v7.3.0+";
          } else if (
            stderr.includes("is not recognized") ||
            stderr.includes("ENOENT")
          ) {
            output +=
              "Rojo not found. Configure your Rojo path in settings, or use the Studio Plugin for DataModel info instead";
            if (!getStudioPluginValue("enabled", false)) {
              options.push("Setup Plugin");
            }
            options.push("Configure Settings");
          } else {
            output += stderr;
          }
        }

        vscode.window.showWarningMessage(output, ...options).then((value) => {
          if (value === "Retry") {
            startSourcemapGeneration(client, workspaceFolder);
          } else if (value === "Setup Plugin") {
            setupStudioPlugin(client);
          } else if (value === "Configure Settings") {
            vscode.commands.executeCommand(
              "workbench.action.openWorkspaceSettings",
              "luau-lsp.sourcemap",
            );
          }
        });
      }
    });

    return childProcess;
  };

  if (useVSCodeWatcher && workspaceFolder) {
    spawnChildProcess();

    const watcher = vscode.workspace.createFileSystemWatcher(
      new vscode.RelativePattern(workspaceFolder, getFilePattern()),
      /* ignoreCreateEvents = */ false,
      /* ignoreChangeEvents = */ true,
      /* ignoreDeleteEvents = */ false,
    );

    let debounceTimer: NodeJS.Timeout;
    watcher.onDidCreate(() => {
      clearTimeout(debounceTimer);
      debounceTimer = setTimeout(spawnChildProcess, 1000);
    });
    watcher.onDidDelete(() => {
      clearTimeout(debounceTimer);
      debounceTimer = setTimeout(spawnChildProcess, 1000);
    });

    addSourcemapDisposable(workspaceFolder, watcher);
  } else {
    const childProcess = await spawnChildProcess();
    if (childProcess) {
      childProcess.on("close", (code) => {
        cleanupSourcemapDisposables(workspaceFolder);

        if (code === 0) {
          vscode.window
            .showWarningMessage(
              "Sourcemap generator ended. No further updates will be tracked. If the generator does not support file watching, enable luau-lsp.sourcemap.useVSCodeWatcher",
              "Restart",
              "Configure Settings",
            )
            .then((value) => {
              if (value === "Restart") {
                startSourcemapGeneration(client, workspaceFolder);
              } else if (value === "Configure Settings") {
                vscode.commands.executeCommand(
                  "workbench.action.openWorkspaceSettings",
                  "luau-lsp.sourcemap",
                );
              }
            });
        }
      });
      addSourcemapDisposable(
        workspaceFolder,
        new vscode.Disposable(() => {
          if (childProcess.killed) {
            return;
          }
          childProcess.kill();
        }),
      );
    }
  }
};

const startRemotePoller = (client: LanguageClient, remoteUrl: string) => {
  // Normalize URL (strip trailing slash)
  const baseUrl = remoteUrl.replace(/\/+$/, "");
  let isConnected = false;
  let hasRemoteTree = false;
  let pollInFlight = false;
  let lastTreeJson: string | undefined;
  let treeEtag: string | undefined;
  const generation = ++remotePollerGeneration;
  setRemoteRelayInfo({ url: baseUrl, connected: false });

  const markDisconnected = (reason?: unknown) => {
    const shouldClearTree = hasRemoteTree || isConnected;
    hasRemoteTree = false;
    isConnected = false;
    lastTreeJson = undefined;
    treeEtag = undefined;
    isInitialSyncDone = false;
    isSyncing = false;
    activePid = undefined;
    activeUsername = undefined;
    activeUserId = undefined;
    setRemoteRelayInfo({ url: baseUrl, connected: false });
    if (shouldClearTree) {
      client.sendNotification("$/plugin/clear");
    }
    updatePidStatusBar();
    if (reason !== undefined) {
      client.info(`Remote LSP disconnected: ${reason}`);
    }
  };

  const poll = async () => {
    if (pollInFlight || generation !== remotePollerGeneration) {
      return;
    }
    pollInFlight = true;
    try {
      const dataRes = await fetch(`${baseUrl}/relay/data`, {
        headers: treeEtag ? { "If-None-Match": treeEtag } : undefined,
        signal: AbortSignal.timeout(5000),
      });
      if (generation !== remotePollerGeneration) {
        return;
      }
      if (dataRes.status === 204) {
        markDisconnected();
      } else if (!dataRes.ok) {
        markDisconnected(`HTTP ${dataRes.status}`);
      } else if (dataRes.status !== 304 && dataRes.ok) {
        treeEtag = dataRes.headers.get("etag") ?? undefined;
        const treeJson = await dataRes.text();
        if (generation !== remotePollerGeneration) {
          return;
        }

        if (treeJson !== lastTreeJson && treeJson.trim() !== "") {
          lastTreeJson = treeJson;
          try {
            const tree = JSON.parse(treeJson);
            client.sendNotification("$/executor/full", {
              tree,
            });
            hasRemoteTree = true;
            isInitialSyncDone = true;
            isSyncing = false;
            updatePidStatusBar();
          } catch (e) {
            console.error("Failed to parse tree JSON", e);
          }
        }
      }

      // Fetch info for status bar
      try {
        const infoRes = await fetch(`${baseUrl}/relay/info`, {
          signal: AbortSignal.timeout(3000),
        });
        if (generation !== remotePollerGeneration) {
          return;
        }
        if (infoRes.ok) {
          const info = (await infoRes.json()) as any;
          setRemoteRelayInfo({
            url: baseUrl,
            connected: info.connected === true,
            username:
              typeof info.username === "string" ? info.username : undefined,
            userId: typeof info.userId === "number" ? info.userId : undefined,
          });
          if (info.connected) {
            if (!isConnected) {
              isConnected = true;
              isInitialSyncDone = hasRemoteTree;
              isSyncing = !hasRemoteTree;
              vscode.window.showInformationMessage(
                `Roblox Live LSP: Connected to remote LSP (${info.username || "PID " + info.pid})`,
              );
            }
            if (info.username && info.username !== activeUsername) {
              activeUsername = info.username;
              updatePidStatusBar();
            }
            if (info.userId && info.userId !== activeUserId) {
              activeUserId = info.userId;
              updatePidStatusBar();
            }
            if (info.pid && info.pid !== activePid) {
              activePid = info.pid;
              updatePidStatusBar();
            }
          } else {
            markDisconnected();
          }
        }
      } catch {
        // Info endpoint is optional, don't fail on it
      }
    } catch (err) {
      if (generation === remotePollerGeneration) {
        markDisconnected(err);
      }
    } finally {
      pollInFlight = false;
    }
  };

  // Initial poll
  poll();
  // Poll every 2 seconds
  remotePollerInterval = setInterval(poll, 2000);
};

const stopRemotePoller = () => {
  remotePollerGeneration++;
  if (remotePollerInterval) {
    clearInterval(remotePollerInterval);
    remotePollerInterval = undefined;
  }
  setRemoteRelayInfo();
};

const connectToRemoteLsp = async (
  platformContext: PlatformContext,
  remoteUrl: string,
) => {
  const url = remoteUrl.replace(/\/+$/, "");
  await vscode.workspace
    .getConfiguration("luau-lsp.dataModel")
    .update("remoteUrl", url, vscode.ConfigurationTarget.Workspace);

  stopRemotePoller();
  platformContext.client?.sendNotification("$/plugin/clear");
  activeRemoteUrl = url;
  autoDetectMode = false;
  manualPid = undefined;
  await updateExternalConnection(platformContext.client);
  setExecutorSelected(false);
  activePid = undefined;
  activeUsername = undefined;
  activeUserId = undefined;
  isInitialSyncDone = false;

  if (platformContext.client) {
    startRemotePoller(platformContext.client, url);
  }

  updatePidStatusBar();
  vscode.window.showInformationMessage(`Connecting to remote LSP: ${url}`);
};

const updateExternalConnection = async (client: LanguageClient | undefined) => {
  if (!client || process.platform !== "win32") {
    return;
  }
  setExecutorSelected(
    !autoDetectMode && manualPid === undefined && !activeRemoteUrl,
  );
  if (autoDetectMode || manualPid !== undefined) {
    stopRemotePoller();
    activeRemoteUrl = undefined;
  }
  await client.sendNotification("$/roblox/attachProcess", {
    pid: autoDetectMode ? 0 : (manualPid ?? 0),
    autoDetect: autoDetectMode,
    versionHash: activeCustomVersionHash ?? "",
  });
};

// --- DataModel Provider ---
// Starts the appropriate DataModel provider (external or executor) based on settings.
// This runs in parallel with Rojo — Rojo provides file structure, this provides live game data.
const startDataModelProvider = async (
  client: LanguageClient | undefined,
  context: vscode.ExtensionContext,
) => {
  if (!client) return;

  const dmConfig = vscode.workspace.getConfiguration("luau-lsp.dataModel");
  let provider = dmConfig.get<string>("provider", "auto");

  if (provider === "auto") {
    provider = process.platform === "win32" ? "external" : "executor";
  }

  if (provider === "none") return;
  if (provider === "executor" || provider === "remote")
    setExecutorSelected(provider === "executor");

  // Keep the old value working for existing user settings.
  if (provider === "external" || provider === "dm-reader") {
    if (process.platform !== "win32") {
      vscode.window.showErrorMessage(
        "The external provider is only supported on Windows. Set dataModel.provider to 'executor' or 'auto'.",
      );
      return;
    }

    await updateExternalConnection(client);
  }

  // Always start the executor/relay server regardless of provider
  // This enables: executor bridge connections, relay endpoints, and connection info/script copy
  if (provider !== "executor") {
    // Start it quietly alongside external/remote providers (don't set callbacks that conflict)
    await startExecutorServer(client, context, {
      onActiveChanged: () => {
        updatePidStatusBar();
      },
      onConnected: (execClient) => {
        updatePidStatusBar();
        vscode.window.showInformationMessage(
          `Roblox Live LSP: Executor client connected${execClient.username ? ` (${execClient.username})` : ""}.`,
        );
      },
      onDisconnected: (_clientId) => {
        updatePidStatusBar();
      },
    });
  } else {
    await startExecutorServer(client, context, {
      onConnected: (execClient) => {
        isInitialSyncDone = true;
        isSyncing = false;
        if (execClient.username) {
          activeUsername = execClient.username;
          activeUserId = execClient.userId;
        }
        updatePidStatusBar();
        vscode.window.showInformationMessage(
          `Roblox Live LSP: Executor connected${execClient.username ? ` (${execClient.username})` : ""}, DataModel synced.`,
        );
      },
      onActiveChanged: (execClient) => {
        if (execClient) {
          activeUsername = execClient.username;
          activeUserId = execClient.userId;
          isInitialSyncDone = true;
          isSyncing = false;
        } else {
          activeUsername = undefined;
          activeUserId = undefined;
          isInitialSyncDone = false;
        }
        updatePidStatusBar();
      },
      onDisconnected: (_clientId) => {
        updatePidStatusBar();
      },
    });
  }

  if (provider === "remote") {
    const remoteUrl = dmConfig.get<string>("remoteUrl", "").trim();
    if (!remoteUrl) {
      vscode.window.showErrorMessage(
        "dataModel.provider is set to 'remote' but dataModel.remoteUrl is empty.",
      );
      return;
    }

    activeRemoteUrl = remoteUrl;
    setExecutorSelected(false);
    startRemotePoller(client, remoteUrl);
  }

  checkShowPidStatusBar();
};

const startPluginServer = async (client: LanguageClient | undefined) => {
  if (pluginServer) {
    return;
  }

  const app = express();
  app.use(
    express.json({
      limit: getStudioPluginValue("maximumRequestBodySize", "3mb"),
    }),
  );

  app.post("/full", (req, res) => {
    if (!client) {
      return res.sendStatus(500);
    }

    if (req.body.tree) {
      client.sendNotification("$/plugin/full", req.body.tree);
      res.sendStatus(200);
    } else {
      res.sendStatus(400);
    }
  });

  app.post("/clear", (_req, res) => {
    if (!client) {
      return res.sendStatus(500);
    }

    client.sendNotification("$/plugin/clear");
    res.sendStatus(200);
  });

  app.get("/get-file-paths", async (_req, res) => {
    try {
      const uris = await vscode.workspace.findFiles(getFilePattern());
      res.json({
        files: uris.map((uri: vscode.Uri) => uri.fsPath),
      });
    } catch (error) {
      console.error("Error getting file paths:", error);
      res.status(500).json({ error: "Failed to get file paths" });
    }
  });

  const errorHandler: ErrorRequestHandler = (err, req, res, next) => {
    if (res.headersSent) {
      return next(err);
    }

    if (err && err.type === "entity.too.large") {
      res
        .status(413)
        .send(
          `Result is too large. Limit: ${bytesFormat(err.limit)}, Received: ${bytesFormat(err.received)}.\n` +
            `Increase your available limits by updating the 'luau-lsp.studioPlugin.maximumRequestBodySize' property in VSCode, or by reducing the include list in the Studio Plugin settings`,
        );
    }
  };

  app.use(errorHandler);

  const port = getStudioPluginValue("port", 3667);
  pluginServer = app
    .listen(port, () => {
      vscode.window.showInformationMessage(
        `Luau Language Server Studio Plugin is now listening on port ${port}`,
      );
    })
    .on("error", (err) => {
      if ((err as any).code === "EADDRINUSE") {
        vscode.window
          .showErrorMessage(
            `Failed to start Luau Language Server Studio Plugin on port ${port}: Port already in use. Check there are no other servers running on this port, or change the port in settings`,
            "Reconnect",
            "Change Port Configuration",
          )
          .then((value) => {
            if (value === "Reconnect") {
              stopPluginServer(true);
              startPluginServer(client);
            } else if (value === "Change Port Configuration") {
              vscode.commands.executeCommand(
                "workbench.action.openWorkspaceSettings",
                "luau-lsp.studioPlugin.port",
              );
            }
          });
      } else {
        vscode.window.showErrorMessage(
          `Failed to start Luau Language Server Studio Plugin on port ${port}: ${err}`,
        );
      }
    });
};

const stopPluginServer = async (isDeactivating = false) => {
  if (pluginServer) {
    pluginServer.close();
    pluginServer = undefined;

    if (!isDeactivating) {
      vscode.window.showInformationMessage(
        `Luau Language Server Studio Plugin has disconnected`,
      );
    }
  }
};

export const onActivate = async (
  platformContext: PlatformContext,
  context: vscode.ExtensionContext,
) => {
  extensionContext = context;
  context.subscriptions.push(
    vscode.commands.registerCommand("luau-lsp.selectRobloxPid", async () => {
      const log = platformContext.client
        ? platformContext.client.info.bind(platformContext.client)
        : console.log;
      _pickerLog = log;

      const items: vscode.QuickPickItem[] = [];
      const activeExecClient = getActiveExecutorClient();
      const executorItems = new Map<vscode.QuickPickItem, string>();
      const executorClients = getConnectedExecutorClients();
      const isWin32 = process.platform === "win32";
      const execPort = getExecutorPort();
      const configuredPort = vscode.workspace
        .getConfiguration("luau-lsp.dataModel")
        .get<number>("executorPort", 1373);
      const normalizedActiveRemoteUrl = activeRemoteUrl?.replace(/\/+$/, "");
      const otherCursorInstances = (
        await discoverOtherCursorLspInstances(configuredPort, execPort)
      ).filter((instance) => instance.connectUrl !== normalizedActiveRemoteUrl);
      const otherCursorItems = new Map<
        vscode.QuickPickItem,
        OtherCursorLspInstance
      >();

      log(
        `[Picker] Opening picker. isWin32=${isWin32}, executorClients=${executorClients.length}, activeExecClient=${activeExecClient?.id ?? "none"}, execPort=${execPort ?? "none"}, activePid=${activePid ?? "none"}, autoDetect=${autoDetectMode}`,
      );

      // --- Connected Clients section ---
      const hasClients =
        executorClients.length > 0 ||
        otherCursorInstances.length > 0 ||
        isWin32 ||
        !!activeRemoteUrl;

      if (hasClients) {
        items.push({
          label: "Connected Clients",
          kind: vscode.QuickPickItemKind.Separator,
        });
      }

      // Remote LSP connection
      if (activeRemoteUrl) {
        const remoteName = activeUsername || activeRemoteUrl;
        const isActive = isInitialSyncDone;

        let iconPath: vscode.Uri | vscode.ThemeIcon = new vscode.ThemeIcon(
          "cloud",
        );
        if (activeUserId && activeUserId > 0) {
          const avatarPath =
            avatarFileCache.get(activeUserId) ||
            (await getLocalAvatarFilePath(activeUserId));
          if (avatarPath && fs.existsSync(avatarPath)) {
            iconPath = vscode.Uri.file(avatarPath);
          }
        }

        // If activeRemoteUrl is set, we are polling. If not active, it might mean the host has no client.
        items.push({
          label: `${remoteName}${isActive ? " $(check)" : ""}`,
          description: `Remote — ${activeRemoteUrl}`,
          detail: isActive
            ? "Connected and synced"
            : "Connected to relay (Waiting for host to join a game...)",
          iconPath,
          alwaysShow: true,
        });
      }

      // Active clients exposed by other Cursor windows on this machine
      for (const instance of otherCursorInstances) {
        let iconPath: vscode.Uri | vscode.ThemeIcon = new vscode.ThemeIcon(
          "window",
        );
        if (instance.userId && instance.userId > 0) {
          const avatarPath =
            avatarFileCache.get(instance.userId) ||
            (await getLocalAvatarFilePath(instance.userId));
          if (avatarPath && fs.existsSync(avatarPath)) {
            iconPath = vscode.Uri.file(avatarPath);
          }
        }

        const item: vscode.QuickPickItem = {
          label: instance.username || "Other Cursor LSP",
          description: `Other Cursor window — ${instance.relayUrl}`,
          detail: instance.connected
            ? `Connected via ${instance.connectUrl}`
            : `Waiting for a client via ${instance.connectUrl}`,
          iconPath,
          alwaysShow: true,
        };
        items.push(item);
        otherCursorItems.set(item, instance);
      }

      // Executor clients
      for (const ec of executorClients) {
        const isActive = activeExecClient?.id === ec.id;
        log(
          `[Picker] Executor client: id=${ec.id}, username=${ec.username}, ip=${ec.ip}, isActive=${isActive}`,
        );

        let iconPath: vscode.Uri | vscode.ThemeIcon = new vscode.ThemeIcon(
          "plug",
        );
        if (ec.userId && ec.userId > 0) {
          const avatarPath =
            avatarFileCache.get(ec.userId) ||
            (await getLocalAvatarFilePath(ec.userId));
          if (avatarPath && fs.existsSync(avatarPath)) {
            iconPath = vscode.Uri.file(avatarPath);
          }
        }

        const item: vscode.QuickPickItem = {
          label: `${ec.username || ec.ip}${isActive ? " $(check)" : ""}`,
          description: "Executor",
          detail: `Connected ${ec.connectedAt.toLocaleTimeString()} from ${ec.ip}`,
          iconPath,
          alwaysShow: true,
        };
        items.push(item);
        executorItems.set(item, ec.id);
      }

      // External provider processes (Windows only)
      let processes: RobloxProcess[] = [];
      if (isWin32) {
        processes = await getRobloxProcesses();
        log(`[Picker] External processes found: ${processes.length}`);
        for (const p of processes) {
          const isActive = activePid === p.pid && !activeExecClient;
          log(
            `[Picker] Process: pid=${p.pid}, name=${p.name}, userId=${p.userId}, isActive=${isActive}`,
          );

          let iconPath: vscode.Uri | vscode.ThemeIcon = new vscode.ThemeIcon(
            "vm-running",
          );
          if (p.userId && p.userId > 0) {
            const avatarPath =
              avatarFileCache.get(p.userId) ||
              (await getLocalAvatarFilePath(p.userId));
            if (avatarPath && fs.existsSync(avatarPath)) {
              iconPath = vscode.Uri.file(avatarPath);
            }
          }

          items.push({
            label: `${p.name} (PID: ${p.pid})${isActive ? " $(check)" : ""}`,
            description: isActive ? "External" : p.title,
            detail:
              p.userId && p.userId > 0
                ? `User ID: ${p.userId}`
                : `PID: ${p.pid}`,
            iconPath,
            alwaysShow: true,
          });
        }
      }

      log(`[Picker] Total items before actions: ${items.length}`);

      // --- Actions section ---
      items.push({
        label: "Actions",
        kind: vscode.QuickPickItemKind.Separator,
      });

      // Auto Detect toggle (Windows only — external provider required)
      if (isWin32) {
        items.push({
          label: autoDetectMode
            ? "$(search) Auto Detect (ON)"
            : "$(search) Auto Detect (OFF)",
          description: autoDetectMode
            ? "Click to switch to manual PID selection"
            : "Click to enable automatic detection",
        });

        if (!autoDetectMode) {
          items.push({
            label: "$(edit) Enter PID Manually...",
            description: "Manually input a process ID",
          });
        }
      }

      // Executor connection info (always available since server always starts)
      if (execPort) {
        items.push({
          label: "$(terminal) Executor Connection Info",
          description: `Copy connector script`,
        });

        items.push({
          label: "$(broadcast) Relay Info",
          description: `Share your URL so other LSPs can connect`,
        });
      }

      // Remote LSP
      if (activeRemoteUrl) {
        items.push({
          label: "$(debug-disconnect) Disconnect Remote LSP",
          description: activeRemoteUrl,
        });
      } else {
        items.push({
          label: "$(cloud) Connect to Remote LSP...",
          description: "Enter a remote LSP relay URL to poll",
        });
      }

      const selected = await vscode.window.showQuickPick(items, {
        placeHolder: "Select a client or action",
      });

      if (!selected) return;

      const label = selected.label;

      const selectedOtherCursor = otherCursorItems.get(selected);
      if (selectedOtherCursor) {
        await connectToRemoteLsp(
          platformContext,
          selectedOtherCursor.connectUrl,
        );
        return;
      }

      // --- Handle Auto Detect toggle ---
      if (label.includes("Auto Detect")) {
        autoDetectMode = !autoDetectMode;
        manualPid = undefined;
        activePid = undefined;
        activeCustomVersionHash = undefined;
        updatePidStatusBar();
        await updateExternalConnection(platformContext.client);
        const config = vscode.workspace.getConfiguration("luau-lsp.dataModel");
        await config.update(
          "autoDetect",
          autoDetectMode,
          config.inspect("autoDetect")?.workspaceValue === undefined
            ? vscode.ConfigurationTarget.Global
            : vscode.ConfigurationTarget.Workspace,
        );
        return;
      }

      // --- Handle Enter PID Manually ---
      if (label.includes("Enter PID Manually")) {
        const input = await vscode.window.showInputBox({
          prompt: "Enter Roblox Process ID (PID)",
          validateInput: (val) => {
            const num = parseInt(val, 10);
            if (isNaN(num) || num <= 0)
              return "Please enter a valid positive number";
            return null;
          },
        });
        if (input) {
          manualPid = activePid = parseInt(input, 10);
          autoDetectMode = false;
          updatePidStatusBar();
          await updateExternalConnection(platformContext.client);
        }
        return;
      }

      // --- Handle Executor Connection Info ---
      if (label.includes("Executor Connection Info") && execPort) {
        const hosts = getAvailableHosts(execPort);
        const hostItems = hosts.map((h) => ({
          label: h.label,
          description: h.description,
          detail: `Copy: ${generateConnectorScript(h.host)}`,
        }));

        const selectedHost = await vscode.window.showQuickPick(hostItems, {
          placeHolder: "Select a network to copy the connector script for",
        });

        if (selectedHost) {
          const host = hosts.find(
            (h) => h.description === selectedHost.description,
          );
          if (host) {
            const script = generateConnectorScript(host.host);
            await vscode.env.clipboard.writeText(script);
            vscode.window.showInformationMessage(
              `Connector script copied to clipboard (${host.host})`,
            );
          }
        }
        return;
      }

      // --- Handle Relay Info ---
      if (label.includes("Relay Info") && execPort) {
        const hosts = getAvailableHosts(execPort);
        const relayItems = hosts.map((h) => ({
          label: h.label,
          description: `http://${h.host}`,
          detail: `Paste this into "Connect to Remote LSP" on another machine`,
        }));

        const selectedRelay = await vscode.window.showQuickPick(relayItems, {
          placeHolder: "Relay URLs — select to copy",
        });

        if (selectedRelay) {
          const url = selectedRelay.description;
          await vscode.env.clipboard.writeText(url);
          vscode.window.showInformationMessage(`Relay URL copied: ${url}`);
        }
        return;
      }

      // --- Handle Disconnect Remote LSP ---
      if (label.includes("Disconnect Remote LSP")) {
        stopRemotePoller();
        platformContext.client?.sendNotification("$/plugin/clear");
        activeRemoteUrl = undefined;
        activePid = undefined;
        activeUsername = undefined;
        activeUserId = undefined;
        isInitialSyncDone = false;
        updatePidStatusBar();
        vscode.window.showInformationMessage("Disconnected from remote LSP.");
        return;
      }

      // --- Handle Connect to Remote LSP ---
      if (label.includes("Connect to Remote LSP")) {
        const currentRemoteUrl = vscode.workspace
          .getConfiguration("luau-lsp.dataModel")
          .get<string>("remoteUrl", "");

        const url = await vscode.window.showInputBox({
          prompt:
            "Enter the remote LSP relay URL (e.g. http://192.168.1.100:1373)",
          value: currentRemoteUrl,
          placeHolder: "http://192.168.1.100:1373",
        });

        if (url !== undefined && url.trim() !== "") {
          await connectToRemoteLsp(platformContext, url.trim());
        }
        return;
      }

      const executorId = executorItems.get(selected);
      if (executorId) {
        stopRemotePoller();
        activeRemoteUrl = undefined;
        autoDetectMode = false;
        manualPid = activePid = undefined;
        activeUsername = undefined;
        activeUserId = undefined;
        isSyncing = false;
        await updateExternalConnection(platformContext.client);
        setDmReaderRelayInfo();
        setActiveExecutorClient(
          executorId,
          platformContext.client ?? undefined,
        );
        updatePidStatusBar();
        return;
      }

      // --- Handle external provider PID selection ---
      const pidMatch = label.match(/\(PID:\s*(\d+)\)/);
      if (pidMatch) {
        manualPid = activePid = parseInt(pidMatch[1], 10);
        autoDetectMode = false;
        const foundProc = processes.find((p) => p.pid === activePid);
        if (foundProc && foundProc.dataModelFound === false) {
          const inputVersion = await vscode.window.showInputBox({
            prompt: `Offsets/DataModel failed for Roblox PID ${activePid}. Enter Roblox Version Hash:`,
            value: foundProc.versionHash || activeCustomVersionHash || "",
            placeHolder: "version-ddf02245bdbb428c",
          });
          if (inputVersion !== undefined) {
            activeCustomVersionHash =
              inputVersion.trim() !== "" ? inputVersion.trim() : undefined;
          }
        }
        updatePidStatusBar();
        await updateExternalConnection(platformContext.client);
        return;
      }
    }),
  );

  checkShowPidStatusBar();

  const startSourcemapGenerationForAllFolders = () => {
    if (
      vscode.workspace.workspaceFolders &&
      vscode.workspace.workspaceFolders.length > 0
    ) {
      for (const folder of vscode.workspace.workspaceFolders) {
        startSourcemapGeneration(platformContext.client, folder);
      }
    } else {
      startSourcemapGeneration(platformContext.client, undefined as any);
    }
  };

  context.subscriptions.push(
    vscode.commands.registerCommand(
      "luau-lsp.regenerateSourcemap",
      startSourcemapGenerationForAllFolders,
    ),
  );

  context.subscriptions.push(
    vscode.commands.registerCommand("luau-lsp.setupStudioPlugin", () =>
      setupStudioPlugin(platformContext.client),
    ),
  );

  context.subscriptions.push(
    vscode.workspace.onDidChangeConfiguration(async (e) => {
      if (e.affectsConfiguration("luau-lsp.dataModel.autoDetect")) {
        const enabled = vscode.workspace
          .getConfiguration("luau-lsp.dataModel")
          .get<boolean>("autoDetect", false);
        if (enabled !== autoDetectMode) {
          autoDetectMode = enabled;
          manualPid = undefined;
          activePid = undefined;
          activeCustomVersionHash = undefined;
          updatePidStatusBar();
          await updateExternalConnection(platformContext.client);
        }
      }

      if (
        e.affectsConfiguration("luau-lsp.sourcemap") ||
        e.affectsConfiguration("luau-lsp.analyzeLuaFiles")
      ) {
        checkShowPidStatusBar();
        if (
          vscode.workspace.workspaceFolders &&
          vscode.workspace.workspaceFolders.length > 0
        ) {
          for (const folder of vscode.workspace.workspaceFolders) {
            const config = vscode.workspace.getConfiguration(
              "luau-lsp.sourcemap",
              folder,
            );

            if (
              !config.get<boolean>("enabled") ||
              !config.get<boolean>("autogenerate")
            ) {
              cleanupSourcemapDisposables(folder);
            } else {
              startSourcemapGeneration(platformContext.client, folder);
            }
          }
        } else {
          const config =
            vscode.workspace.getConfiguration("luau-lsp.sourcemap");
          if (
            !config.get<boolean>("enabled") ||
            !config.get<boolean>("autogenerate")
          ) {
            cleanupSourcemapDisposables(undefined as any);
          } else {
            startSourcemapGeneration(platformContext.client, undefined as any);
          }
        }
      } else if (
        e.affectsConfiguration("luau-lsp.studioPlugin") ||
        e.affectsConfiguration("luau-lsp.plugin") ||
        e.affectsConfiguration("luau-lsp.analyzeLuaFiles")
      ) {
        if (getStudioPluginValue("enabled", false)) {
          stopPluginServer(true);
          startPluginServer(platformContext.client);
        } else {
          stopPluginServer();
        }
      }
    }),
  );

  // Moved startSourcemapGenerationForAllFolders to postLanguageServerStart
};

export const preLanguageServerStart = async (
  context: vscode.ExtensionContext,
) => {
  // Load roblox type definitions
  const typesConfig = vscode.workspace.getConfiguration("luau-lsp.types");
  const platformConfig = vscode.workspace.getConfiguration("luau-lsp.platform");

  // TODO: Cleanup when deprecated luau-lsp.types.roblox is deleted
  // We need to respect the new setting as well as the old setting. We check for "&&" since they are on by default
  if (
    platformConfig.get<string>("type") === "roblox" &&
    typesConfig.get<boolean>("roblox")
  ) {
    const securityLevel =
      typesConfig.get<string>("robloxSecurityLevel") ?? "RobloxScriptSecurity";

    return {
      definitions: {
        ["@roblox"]: {
          url: globalTypesEndpointForSecurityLevel(securityLevel),
          outputUri: globalTypesUri(context, securityLevel, "Prod"),
        },
      },
      documentation: [{ url: API_DOCS, outputUri: apiDocsUri(context) }],
    };
  } else {
    return {
      definitions: undefined,
      documentation: [
        { url: LUAU_API_DOCS, outputUri: luauApiDocsUri(context) },
      ],
    };
  }
};

export const postLanguageServerStart = async (
  platformContext: PlatformContext,
  context: vscode.ExtensionContext,
) => {
  if (getStudioPluginValue("enabled", false)) {
    startPluginServer(platformContext.client);
  }

  // Always start Rojo sourcemap generation
  if (
    vscode.workspace.workspaceFolders &&
    vscode.workspace.workspaceFolders.length > 0
  ) {
    for (const folder of vscode.workspace.workspaceFolders) {
      startSourcemapGeneration(platformContext.client, folder);
    }
  } else {
    startSourcemapGeneration(platformContext.client, undefined as any);
  }

  // Register copy executor script commands
  if (platformContext.client) {
    context.subscriptions.push(
      vscode.commands.registerCommand("luau-lsp.copyExecutorScript", () => {
        const port = getExecutorPort();
        if (!port) {
          vscode.window.showErrorMessage("Executor server is not running.");
          return;
        }
        const script = generateConnectorScript(`localhost:${port}`);
        vscode.env.clipboard.writeText(script);
        vscode.window.showInformationMessage(
          "Copied executor script to clipboard (localhost)",
        );
      }),
      vscode.commands.registerCommand(
        "luau-lsp.copyExecutorScriptLAN",
        async () => {
          const port = getExecutorPort();
          if (!port) {
            vscode.window.showErrorMessage("Executor server is not running.");
            return;
          }
          const localIP = await getLocalIP();
          const script = generateConnectorScript(`${localIP}:${port}`);
          vscode.env.clipboard.writeText(script);
          vscode.window.showInformationMessage(
            `Copied executor script to clipboard (LAN: ${localIP})`,
          );
        },
      ),
    );
  }

  let hasShownSyncNotif = false;
  if (platformContext.client) {
    platformContext.client.onNotification(
      "$/roblox/dmReaderInfo",
      async (params: any) => {
        if (!autoDetectMode && manualPid === undefined) return;
        if (params.status === "disconnected") {
          setDmReaderRelayInfo();
          platformContext.client!.sendNotification("$/plugin/clear");
          activePid = undefined;
          activeUserId = undefined;
          activeUsername = undefined;
          isInitialSyncDone = false;
          isSyncing = false;
          hasShownSyncNotif = false;
          updatePidStatusBar();
        } else if (params.status === "warning") {
          vscode.window.showWarningMessage(
            `Roblox Live LSP: ${params.message || "Unknown warning from external provider"}`,
          );
        } else if (params.status === "done") {
          setDmReaderRelayInfo({
            pid: params.pid || 0,
            username: params.username || undefined,
            userId: params.userId || undefined,
          });
          if (params.pid && params.pid !== activePid) {
            activePid = params.pid;
            isInitialSyncDone = false;
            isSyncing = true;
            hasShownSyncNotif = false;
            updatePidStatusBar();
          }

          let userUpdated = false;
          if (params.username && params.username !== activeUsername) {
            activeUsername = params.username;
            userUpdated = true;
          }

          if (
            params.userId &&
            params.userId > 0 &&
            params.userId !== activeUserId
          ) {
            activeUserId = params.userId;
            const uname = await getRobloxUsername(params.userId);
            if (uname) {
              activeUsername = uname;
              userUpdated = true;
            }
          }

          if (userUpdated) {
            updatePidStatusBar();
          }

          if (!isInitialSyncDone) {
            isInitialSyncDone = true;
            isSyncing = false;
            updatePidStatusBar();
            if (!hasShownSyncNotif) {
              hasShownSyncNotif = true;
              const playerStr =
                activeUsername ||
                (activePid !== undefined ? `PID ${activePid}` : "Roblox");
              vscode.window.showInformationMessage(
                `Roblox Live LSP: DataModel initial sync completed (${playerStr})`,
              );
            }
          }
        }
      },
    );
    platformContext.client.onNotification(
      "$/roblox/dmReaderTreeChanged",
      async () => {
        if (!autoDetectMode && manualPid === undefined) return;
        platformContext.client!.sendNotification(
          "$/roblox/applyPendingPluginData",
          {},
        );
        invalidateDmReaderRelayTree();
      },
    );
  }
  await startDataModelProvider(platformContext.client, context);
};

export const onDeactivate = () => {
  if (pidStatusBarItem) {
    pidStatusBarItem.dispose();
    pidStatusBarItem = undefined;
  }
  stopExecutorServer();
  stopRemotePoller();
  return [
    ...Array.from(sourcemapDisposables.keys()).map((workspace) =>
      cleanupSourcemapDisposables(workspace),
    ),
    stopPluginServer(true),
  ];
};

// --- Utilities ---
async function getLocalIP(): Promise<string> {
  const { promisify } = await import("util");
  const { exec } = await import("child_process");
  const execAsync = promisify(exec);

  const platform = os.platform();
  let command: string;
  if (platform === "win32") {
    command = 'ipconfig | findstr /i "IPv4 Address"';
  } else if (platform === "darwin") {
    command = "ipconfig getifaddr en0";
  } else {
    command = "hostname -I | awk '{print $1}'";
  }

  try {
    const { stdout } = await execAsync(command);
    let ip = stdout.trim();
    if (platform === "win32" && ip) {
      const match = ip.match(/\d+\.\d+\.\d+\.\d+/);
      ip = match ? match[0] : "localhost";
    }
    return ip || "localhost";
  } catch {
    return "localhost";
  }
}
