import * as vscode from "vscode";
import * as utils from "./utils";
import path from "path";

export const isExternalFile = (path: string) => {
  return path.startsWith("http://") || path.startsWith("https://");
};

export const outputLocationForDefinition = (
  context: vscode.ExtensionContext,
  packageName: string,
) => {
  return vscode.Uri.joinPath(
    context.globalStorageUri,
    "definitions",
    `${packageName}.d.luau`,
  );
};

export const outputLocationForDocumentation = (
  context: vscode.ExtensionContext,
  documentationPath: string,
) => {
  return vscode.Uri.joinPath(
    context.globalStorageUri,
    "documentation",
    path.basename(documentationPath),
  );
};

export const anyFileIsMissing = async (uris: vscode.Uri[]) => {
  return (
    await Promise.all(uris.map(async (uri) => await utils.exists(uri)))
  ).includes(false);
};

/**
 * Check whether we should re-fetch definitions files from external sources.
 * We configure to re-fetch once a day.
 *
 * NOTE: This function has a side-effect, you should call once and re-use the result throughout your code.
 * Calling this function twice will return false the second time.
 */
export const shouldFetchDefinitions = (context: vscode.ExtensionContext) => {
  const lastUpdate = context.globalState.get<number>("last-api-update") ?? 0;
  const currentTimeMs = Date.now();

  if (currentTimeMs - lastUpdate > 1000 * 60 * 60 * 24) {
    context.globalState.update("last-api-update", currentTimeMs);
    return true;
  } else {
    return false;
  }
};

export interface DownloadFileDefinition {
  url: string;
  outputUri: vscode.Uri;
}

/**
 * Fetch a single file with retry and timeout.
 */
const fetchWithRetry = async (
  url: string,
  retries: number = 2,
  timeoutMs: number = 15000,
): Promise<ArrayBuffer> => {
  for (let attempt = 0; attempt <= retries; attempt++) {
    try {
      const controller = new AbortController();
      const timer = setTimeout(() => controller.abort(), timeoutMs);
      const response = await fetch(url, { signal: controller.signal });
      clearTimeout(timer);

      if (!response.ok) {
        throw new Error(`HTTP ${response.status} ${response.statusText}`);
      }
      return await response.arrayBuffer();
    } catch (err) {
      if (attempt === retries) {
        throw err;
      }
      // Wait before retrying (500ms, then 1500ms)
      await new Promise((r) => setTimeout(r, 500 * (attempt + 1)));
    }
  }
  throw new Error("Unreachable");
};

/**
 * Downloads a set of files from external sources to the provided locations.
 * Each file is downloaded independently — a single failure won't block others.
 */
export const downloadExternalFiles = async (
  files: DownloadFileDefinition[],
) => {
  return vscode.window.withProgress(
    {
      location: vscode.ProgressLocation.Window,
      title: "Luau: Updating API Definitions",
      cancellable: false,
    },
    async () => {
      const results = await Promise.allSettled(
        files.map((info) =>
          fetchWithRetry(info.url).then(async (data) => {
            await vscode.workspace.fs.createDirectory(
              vscode.Uri.joinPath(info.outputUri, ".."),
            );
            return vscode.workspace.fs.writeFile(
              info.outputUri,
              new Uint8Array(data),
            );
          }),
        ),
      );

      const failures = results
        .map((r, i) =>
          r.status === "rejected" ? { file: files[i], reason: r.reason } : null,
        )
        .filter((f) => f !== null);

      if (failures.length > 0) {
        const failedUrls = failures
          .map((f) => {
            try {
              return new URL(f.file.url).pathname;
            } catch {
              return f.file.url;
            }
          })
          .join(", ");
        const firstErr = failures[0].reason;
        const causeMsg = firstErr?.cause ? `, cause: ${firstErr.cause}` : "";
        const action = await vscode.window.showErrorMessage(
          `Failed to download ${failures.length} file(s): ${failedUrls}. ${firstErr}${causeMsg}`,
          "Download Manually",
        );

        if (action === "Download Manually") {
          await manualDownloadFallback(failures.map((f) => f.file));
        }
      }
    },
  );
};

/**
 * Opens failed download URLs in the system browser, then prompts the user
 * to select each downloaded file and copies it to the correct location.
 */
const manualDownloadFallback = async (files: DownloadFileDefinition[]) => {
  for (const file of files) {
    const fileName = file.url.split("/").pop() ?? "file";

    // Open the URL in the default browser
    await vscode.env.openExternal(vscode.Uri.parse(file.url));

    const selected = await vscode.window.showOpenDialog({
      title: `Select the downloaded "${fileName}" file`,
      canSelectMany: false,
      filters: {
        "All Files": ["*"],
      },
      openLabel: "Import",
    });

    if (selected && selected.length > 0) {
      try {
        // Ensure parent directory exists
        const parentDir = vscode.Uri.joinPath(file.outputUri, "..");
        await vscode.workspace.fs.createDirectory(parentDir);

        await vscode.workspace.fs.copy(selected[0], file.outputUri, {
          overwrite: true,
        });
        vscode.window.showInformationMessage(
          `Imported ${fileName} successfully.`,
        );
      } catch (err) {
        vscode.window.showErrorMessage(`Failed to import ${fileName}: ${err}`);
      }
    }
  }
};
