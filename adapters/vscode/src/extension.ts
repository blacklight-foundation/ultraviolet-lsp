import * as path from "path";
import * as vscode from "vscode";
import {
    Executable,
    LanguageClient,
    LanguageClientOptions,
    ServerOptions,
} from "vscode-languageclient/node";

import {
    resolveServerPath,
    serverEnvironment,
} from "./serverResolver";

const SHOW_REFERENCES_COMMAND = "uv-lsp.showReferences";

let client: LanguageClient | undefined;

export async function activate(context: vscode.ExtensionContext): Promise<void> {
    await startLanguageServer(context);

    context.subscriptions.push(
        vscode.commands.registerCommand("ultraviolet.restartLanguageServer", async () => {
            await restartLanguageServer(context);
        })
    );

    context.subscriptions.push(
        vscode.commands.registerCommand(
            SHOW_REFERENCES_COMMAND,
            showReferences
        )
    );

    context.subscriptions.push(
        vscode.workspace.onDidChangeConfiguration(async event => {
            if (event.affectsConfiguration("ultraviolet.languageServer.path")) {
                await restartLanguageServer(context);
            }
        })
    );
}

export async function deactivate(): Promise<void> {
    await stopLanguageServer();
}

async function restartLanguageServer(context: vscode.ExtensionContext): Promise<void> {
    await stopLanguageServer();
    await startLanguageServer(context);
}

async function startLanguageServer(context: vscode.ExtensionContext): Promise<void> {
    if (client !== undefined) {
        return;
    }

    const resolved = resolveServer(context);
    if (resolved.error !== undefined) {
        void vscode.window.showErrorMessage(resolved.error);
        return;
    }
    if (resolved.serverPath === undefined) {
        void vscode.window.showErrorMessage(
            "Ultraviolet language server not found. Set " +
                "ultraviolet.languageServer.path or ULTRAVIOLET_LSP_SERVER."
        );
        return;
    }

    const command = resolved.serverPath;
    const args = serverArguments();
    const executable: Executable = {
        command,
        args,
        options: {
            cwd: workspaceRoot() ?? path.dirname(command),
            env: serverEnvironment(command),
        },
    };
    const serverOptions: ServerOptions = {
        run: executable,
        debug: executable,
    };
    const clientOptions: LanguageClientOptions = {
        documentSelector: [
            {
                scheme: "file",
                language: "ultraviolet",
            },
        ],
        synchronize: {
            configurationSection: "ultraviolet.languageServer",
            fileEvents: [
                vscode.workspace.createFileSystemWatcher("**/*.uv"),
                vscode.workspace.createFileSystemWatcher("**/Ultraviolet.toml"),
            ],
        },
    };

    client = new LanguageClient(
        "ultravioletLanguageServer",
        "Ultraviolet Language Server",
        serverOptions,
        clientOptions
    );
    await client.start();
}

async function stopLanguageServer(): Promise<void> {
    const active = client;
    client = undefined;
    if (active !== undefined) {
        await active.stop();
    }
}

function serverArguments(): string[] {
    return ["--stdio"];
}

interface LspPosition {
    line: number;
    character: number;
}

interface LspRange {
    start: LspPosition;
    end: LspPosition;
}

interface LspLocation {
    uri: string;
    range: LspRange;
}

async function showReferences(
    uriValue: unknown,
    positionValue: unknown,
    locationsValue: unknown
): Promise<void> {
    if (
        typeof uriValue !== "string" ||
        !isLspPosition(positionValue) ||
        !Array.isArray(locationsValue)
    ) {
        return;
    }

    const uri = vscode.Uri.parse(uriValue);
    const position = toVscodePosition(positionValue);
    const locations = locationsValue
        .filter(isLspLocation)
        .map(toVscodeLocation);
    await vscode.commands.executeCommand(
        "editor.action.showReferences",
        uri,
        position,
        locations
    );
}

function toVscodePosition(position: LspPosition): vscode.Position {
    return new vscode.Position(position.line, position.character);
}

function toVscodeLocation(location: LspLocation): vscode.Location {
    return new vscode.Location(
        vscode.Uri.parse(location.uri),
        new vscode.Range(
            toVscodePosition(location.range.start),
            toVscodePosition(location.range.end)
        )
    );
}

function isObject(value: unknown): value is Record<string, unknown> {
    return typeof value === "object" && value !== null;
}

function isLspPosition(value: unknown): value is LspPosition {
    return (
        isObject(value) &&
        typeof value.line === "number" &&
        typeof value.character === "number"
    );
}

function isLspRange(value: unknown): value is LspRange {
    return (
        isObject(value) &&
        isLspPosition(value.start) &&
        isLspPosition(value.end)
    );
}

function isLspLocation(value: unknown): value is LspLocation {
    return (
        isObject(value) &&
        typeof value.uri === "string" &&
        isLspRange(value.range)
    );
}

function resolveServer(context: vscode.ExtensionContext) {
    const configured = vscode.workspace
        .getConfiguration("ultraviolet.languageServer")
        .get<string>("path", "")
        .trim();
    return resolveServerPath({
        extensionPath: context.extensionPath,
        configuredPath: configured,
        environmentPath: process.env.ULTRAVIOLET_LSP_SERVER,
    });
}

function workspaceRoot(): string | undefined {
    const folders = vscode.workspace.workspaceFolders;
    if (folders === undefined || folders.length === 0) {
        return undefined;
    }
    return folders[0].uri.fsPath;
}
