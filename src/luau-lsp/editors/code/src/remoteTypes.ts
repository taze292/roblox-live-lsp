import * as vscode from "vscode";
import * as fs from "fs";
import * as path from "path";
import { fetch } from "undici";
import { LanguageClient, Middleware } from "vscode-languageclient/node";

type RemoteTypeRequest = {
  id: string;
  url: string;
  method?: string;
  body?: string;
  headers?: Record<string, string>;
};

const HTTP_CALL =
  /\b(?:game\s*:\s*(?:HttpGet|HttpGetAsync|HttpPost|HttpPostAsync)|(?:[A-Za-z_]\w*\s*\.\s*)?request|http_request|httprequest)\s*\(/g;
const REMOTE_CACHE_VERSION = 2;

export function remoteTypeCallAt(
  source: string,
  offset: number,
): [number, number] | undefined {
  for (const match of source.matchAll(HTTP_CALL)) {
    let depth = 1;
    let quote = "";
    let escaped = false;
    const open = match.index + match[0].lastIndexOf("(");
    for (let end = open + 1; end < source.length; end++) {
      const char = source[end];
      if (quote) {
        if (escaped) escaped = false;
        else if (char === "\\") escaped = true;
        else if (char === quote) quote = "";
      } else if (char === '"' || char === "'") quote = char;
      else if (char === "(") depth++;
      else if (char === ")" && --depth === 0) {
        if (offset >= match.index && offset <= end)
          return [match.index, end + 1];
        break;
      }
    }
  }
  return undefined;
}

export function remoteTypeHoverMiddleware(): Middleware["provideHover"] {
  return async (document, position, token, next) => {
    const hover = await next(document, position, token);
    const call = remoteTypeCallAt(
      document.getText(),
      document.offsetAt(position),
    );
    if (!call) return hover;

    const link = new vscode.MarkdownString(
      "$(refresh) [Refresh remote type cache](command:luau-lsp.refreshRemoteTypes)",
    );
    link.supportThemeIcons = true;
    link.isTrusted = { enabledCommands: ["luau-lsp.refreshRemoteTypes"] };
    const range = new vscode.Range(
      document.positionAt(call[0]),
      document.positionAt(call[1]),
    );
    if (!hover) return new vscode.Hover(link, range);
    return new vscode.Hover([...hover.contents, link], range);
  };
}

export function registerRemoteTypes(
  context: vscode.ExtensionContext,
  client: LanguageClient,
): vscode.Disposable[] {
  const root = vscode.Uri.joinPath(
    context.globalStorageUri,
    "remote-types",
  ).fsPath;
  const inflight = new Map<string, Promise<void>>();
  const expirations = new Map<string, NodeJS.Timeout>();

  const expireLater = (id: string, delayMs: number) => {
    const old = expirations.get(id);
    if (old) clearTimeout(old);
    const delay = Math.min(delayMs, 0x7fffffff);
    expirations.set(
      id,
      setTimeout(
        () =>
          delayMs > delay
            ? expireLater(id, delayMs - delay)
            : client.sendNotification("$/remoteTypes/expire", { id }),
        delay,
      ),
    );
  };

  const fetchOne = async (request: RemoteTypeRequest, force = false) => {
    if (!vscode.workspace.isTrusted) return;
    const config = vscode.workspace.getConfiguration("luau-lsp.remoteTypes");
    if (!config.get("enabled", false)) return;

    const url = new URL(request.url);
    if (url.protocol !== "http:" && url.protocol !== "https:") return;
    if (url.username || url.password) return;

    await fs.promises.mkdir(root, { recursive: true });
    await fs.promises.writeFile(
      path.join(root, ".luaurc"),
      '{"languageMode":"strict"}\n',
      "utf8",
    );
    const sourcePath = path.join(
      root,
      `${REMOTE_CACHE_VERSION}-${request.id}.luau`,
    );
    const ttlMs =
      Math.max(0, config.get("cacheTtlHours", 168)) * 60 * 60 * 1000;
    const stat = await fs.promises.stat(sourcePath).catch(() => undefined);

    if (force || !stat || Date.now() - stat.mtimeMs >= ttlMs) {
      const response = await fetch(url, {
        method: request.method || "GET",
        body: request.body,
        headers: request.headers,
      });
      if (!response.ok)
        throw new Error(`${response.status} ${response.statusText} for ${url}`);
      await fs.promises.writeFile(sourcePath, await response.text(), "utf8");
    }

    await client.sendNotification("$/remoteTypes/cacheReady", {
      id: request.id,
      path: sourcePath,
    });
    expireLater(request.id, ttlMs);
  };

  return [
    client.onNotification(
      "$/remoteTypes/fetch",
      (request: RemoteTypeRequest) => {
        if (inflight.has(request.id)) return;
        const job = fetchOne(request)
          .catch((error) => {
            vscode.window.showWarningMessage(
              `Remote type fetch failed: ${error}`,
            );
          })
          .finally(() => inflight.delete(request.id));
        inflight.set(request.id, job);
      },
    ),
    vscode.commands.registerCommand("luau-lsp.refreshRemoteTypes", async () => {
      for (const timer of expirations.values()) clearTimeout(timer);
      expirations.clear();
      await fs.promises.rm(root, { recursive: true, force: true });
      await client.sendNotification("$/remoteTypes/refresh");
      vscode.window.showInformationMessage("Remote type cache cleared");
    }),
    vscode.commands.registerCommand(
      "luau-lsp.activateRemoteType",
      (id: string) => client.sendNotification("$/remoteTypes/activate", { id }),
    ),
    { dispose: () => expirations.forEach(clearTimeout) },
  ];
}
