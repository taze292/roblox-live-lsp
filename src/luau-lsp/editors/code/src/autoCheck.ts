import * as vscode from "vscode";
import { ProvideCompletionItemsSignature } from "vscode-languageclient";

const RUN_ON_ACTOR_SNIPPET = new vscode.SnippetString(
  "run_on_actor(${1:actor}, [[\n--!check\n$0\n]])",
);

export function customizeRunOnActorCompletions(
  result: vscode.CompletionItem[] | vscode.CompletionList,
): vscode.CompletionItem[] | vscode.CompletionList {
  const items = Array.isArray(result) ? result : result.items;
  for (const item of items) {
    const label =
      typeof item.label === "string" ? item.label : item.label.label;
    if (label !== "run_on_actor") continue;

    item.insertText = RUN_ON_ACTOR_SNIPPET;
    item.textEdit = undefined;
    item.command = undefined;
  }
  return result;
}

export async function provideAutoCheckCompletions(
  document: vscode.TextDocument,
  position: vscode.Position,
  context: vscode.CompletionContext,
  token: vscode.CancellationToken,
  next: ProvideCompletionItemsSignature,
): Promise<vscode.CompletionItem[] | vscode.CompletionList | undefined> {
  const result = await next(document, position, context, token);
  return result ? customizeRunOnActorCompletions(result) : undefined;
}
