import * as fs from "fs";
import * as path from "path";

export interface ServerResolutionOptions {
    extensionPath: string;
    configuredPath?: string;
    environmentPath?: string;
    platform?: NodeJS.Platform;
    isFile?: (filePath: string) => boolean;
    pathVariable?: string;
}

export interface ServerResolution {
    serverPath?: string;
    error?: string;
}

export function resolveServerPath(
    options: ServerResolutionOptions
): ServerResolution {
    const platform = options.platform ?? process.platform;
    const isFileFn = options.isFile ?? isFile;
    const configured = (options.configuredPath ?? "").trim();
    if (configured.length > 0) {
        const resolved = path.resolve(configured);
        if (isFileFn(resolved)) {
            return { serverPath: resolved };
        }
        return {
            error:
                "Configured Ultraviolet language server path does not exist " +
                `or is not a file: ${configured}`,
        };
    }

    const environmentPath = (options.environmentPath ?? "").trim();
    if (environmentPath.length > 0) {
        const resolved = path.resolve(environmentPath);
        if (isFileFn(resolved)) {
            return { serverPath: resolved };
        }
        return {
            error:
                "ULTRAVIOLET_LSP_SERVER does not exist or is not a file: " +
                environmentPath,
        };
    }

    for (const candidate of serverCandidates(options.extensionPath, platform)) {
        if (isFileFn(candidate)) {
            return { serverPath: candidate };
        }
    }

    // Fall back to a PATH lookup so a developer with `uv-lsp` only on PATH is
    // handled like the other editor adapters (neovim, zed, sublime, jetbrains).
    const pathVariable = options.pathVariable ?? process.env.PATH ?? "";
    for (const candidate of pathCandidates(pathVariable, platform)) {
        if (isFileFn(candidate)) {
            return { serverPath: candidate };
        }
    }
    return {};
}

export function pathCandidates(
    pathVariable: string,
    platform: NodeJS.Platform = process.platform
): string[] {
    const executable = platform === "win32" ? "uv-lsp.exe" : "uv-lsp";
    const candidates: string[] = [];
    for (const entry of pathVariable.split(path.delimiter)) {
        const directory = entry.trim();
        if (directory.length === 0) {
            continue;
        }
        candidates.push(path.join(directory, executable));
    }
    return candidates;
}

export function serverCandidates(
    extensionPath: string,
    platform: NodeJS.Platform = process.platform
): string[] {
    const executable = platform === "win32" ? "uv-lsp.exe" : "uv-lsp";
    const repositoryRoot = path.resolve(extensionPath, "..", "..");
    return [
        path.join(extensionPath, "server", executable),
        path.join(repositoryRoot, "build", "out", "Release", executable),
        path.join(repositoryRoot, "build", "out", "Debug", executable),
    ];
}

export function serverEnvironment(
    command: string,
    platform: NodeJS.Platform = process.platform,
    baseEnvironment: NodeJS.ProcessEnv = process.env,
    isDirectoryFn: (directoryPath: string) => boolean = isDirectory
): NodeJS.ProcessEnv {
    const environment: NodeJS.ProcessEnv = {
        ...baseEnvironment,
    };
    const runtimeDirectory = path.resolve(path.dirname(command), "..", "lib");
    if (!isDirectoryFn(runtimeDirectory)) {
        return environment;
    }
    if (platform === "linux") {
        prependPath(environment, "LD_LIBRARY_PATH", runtimeDirectory);
    } else if (platform === "darwin") {
        prependPath(environment, "DYLD_LIBRARY_PATH", runtimeDirectory);
    }
    return environment;
}

function prependPath(
    environment: NodeJS.ProcessEnv,
    name: string,
    value: string
): void {
    const current = environment[name];
    environment[name] =
        current === undefined || current.length === 0
            ? value
            : `${value}${path.delimiter}${current}`;
}

function isFile(filePath: string): boolean {
    try {
        return fs.statSync(filePath).isFile();
    } catch {
        return false;
    }
}

function isDirectory(directoryPath: string): boolean {
    try {
        return fs.statSync(directoryPath).isDirectory();
    } catch {
        return false;
    }
}
