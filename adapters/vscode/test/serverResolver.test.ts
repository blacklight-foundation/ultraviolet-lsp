import assert from "node:assert/strict";
import * as path from "node:path";
import test from "node:test";

import {
    resolveServerPath,
    serverCandidates,
    serverEnvironment,
} from "../src/serverResolver";

function filePredicate(files: string[]): (filePath: string) => boolean {
    const normalized = new Set(files.map(filePath => path.resolve(filePath)));
    return filePath => normalized.has(path.resolve(filePath));
}

test("resolveServerPath returns configured server path when it exists", () => {
    const configured = path.join("tmp", "custom", "uv-lsp.exe");
    const result = resolveServerPath({
        extensionPath: path.join("repo", "adapters", "vscode"),
        configuredPath: configured,
        environmentPath: path.join("tmp", "fallback", "uv-lsp.exe"),
        platform: "win32",
        isFile: filePredicate([configured]),
    });

    assert.equal(result.serverPath, path.resolve(configured));
    assert.equal(result.error, undefined);
});

test("resolveServerPath rejects invalid configured path before fallback", () => {
    const fallback = serverCandidates(
        path.join("repo", "adapters", "vscode"),
        "win32"
    )[0];
    const result = resolveServerPath({
        extensionPath: path.join("repo", "adapters", "vscode"),
        configuredPath: path.join("tmp", "missing", "uv-lsp.exe"),
        platform: "win32",
        isFile: filePredicate([fallback]),
    });

    assert.equal(result.serverPath, undefined);
    assert.match(result.error ?? "", /Configured Ultraviolet language server path/);
});

test("resolveServerPath rejects invalid environment path before fallback", () => {
    const fallback = serverCandidates(
        path.join("repo", "adapters", "vscode"),
        "linux"
    )[0];
    const result = resolveServerPath({
        extensionPath: path.join("repo", "adapters", "vscode"),
        environmentPath: path.join("tmp", "missing", "uv-lsp"),
        platform: "linux",
        isFile: filePredicate([fallback]),
    });

    assert.equal(result.serverPath, undefined);
    assert.match(result.error ?? "", /ULTRAVIOLET_LSP_SERVER/);
});

test("resolveServerPath falls back to bundled server when explicit paths are unset", () => {
    const extensionPath = path.join("repo", "adapters", "vscode");
    const bundled = serverCandidates(extensionPath, "linux")[0];
    const result = resolveServerPath({
        extensionPath,
        platform: "linux",
        isFile: filePredicate([bundled]),
    });

    assert.equal(result.serverPath, bundled);
    assert.equal(result.error, undefined);
});

test("serverEnvironment prepends Linux runtime library directory", () => {
    const command = path.join("repo", "adapters", "vscode", "server", "uv-lsp");
    const runtimeDirectory = path.resolve(
        path.dirname(command),
        "..",
        "lib"
    );
    const environment = serverEnvironment(
        command,
        "linux",
        { LD_LIBRARY_PATH: path.join("old", "lib") },
        directoryPath => path.resolve(directoryPath) === runtimeDirectory
    );

    assert.equal(
        environment.LD_LIBRARY_PATH,
        `${runtimeDirectory}${path.delimiter}${path.join("old", "lib")}`
    );
});

test("serverEnvironment leaves Windows environment unchanged", () => {
    const command = path.join("repo", "adapters", "vscode", "server", "uv-lsp.exe");
    const environment = serverEnvironment(
        command,
        "win32",
        { PATH: "existing" },
        () => true
    );

    assert.deepEqual(environment, { PATH: "existing" });
});
