const fs = require("fs");
const path = require("path");

const adapterRoot = path.resolve(__dirname, "..");
const repositoryRoot = path.resolve(adapterRoot, "..", "..");
const serverDir = path.join(adapterRoot, "server");
const runtimeLibDir = path.join(adapterRoot, "lib");
const executable = process.platform === "win32" ? "uv-lsp.exe" : "uv-lsp";
const windowsRuntimeFiles = ["icudt72.dll", "icuin72.dll", "icuuc72.dll"];
const linuxRuntimeFiles = [
    "libicui18n.so.72",
    "libicuuc.so.72",
    "libicudata.so.72",
    "icudt72l.dat",
];
const macOSRuntimeFiles = [
    "libicui18n.72.dylib",
    "libicuuc.72.dylib",
    "libicudata.72.dylib",
];

function isFile(filePath) {
    try {
        return fs.statSync(filePath).isFile();
    } catch {
        return false;
    }
}

function candidateDirectories() {
    const installDirectories = [
        path.join(repositoryRoot, "install", "bin"),
    ];
    const buildDirectories = [
        path.join(repositoryRoot, "build", "out", "Release"),
        path.join(repositoryRoot, "build", "out", "Debug"),
    ];
    const discoveredDirectories =
        process.platform === "win32"
            ? [...buildDirectories, ...installDirectories]
            : installDirectories;
    return discoveredDirectories;
}

function configuredServerPath() {
    const configured = process.env.ULTRAVIOLET_LSP_SERVER;
    if (configured === undefined || configured.trim().length === 0) {
        return undefined;
    }

    const resolved = path.resolve(configured);
    if (!isFile(resolved)) {
        throw new Error(
            "ULTRAVIOLET_LSP_SERVER does not exist or is not a file: " +
                configured
        );
    }
    return resolved;
}

function candidateServerPaths() {
    const configured = configuredServerPath();
    return [
        configured,
        ...candidateDirectories().map(directory =>
            path.join(directory, executable)
        ),
    ].filter(candidate => candidate !== undefined);
}

function findServerPath() {
    for (const candidate of candidateServerPaths()) {
        if (isFile(candidate)) {
            return candidate;
        }
    }
    throw new Error(
        `Unable to find ${executable}. Build and install uv-lsp first or set ` +
            "ULTRAVIOLET_LSP_SERVER."
    );
}

function copyFile(source, destination) {
    fs.copyFileSync(source, destination);
    console.log(`staged ${path.relative(adapterRoot, destination)}`);
}

function runtimeFiles() {
    if (process.platform === "linux") {
        return linuxRuntimeFiles;
    }
    if (process.platform === "darwin") {
        return macOSRuntimeFiles;
    }
    return [];
}

function vendoredIcuRuntimeDirectory() {
    if (process.platform === "linux") {
        return path.resolve(
            repositoryRoot,
            "..",
            "ultraviolet",
            "Bootstrap",
            "extern",
            "icu",
            "linux",
            "lib"
        );
    }
    if (process.platform === "darwin") {
        return path.resolve(
            repositoryRoot,
            "..",
            "ultraviolet",
            "Bootstrap",
            "extern",
            "icu",
            "macos",
            "lib"
        );
    }
    return undefined;
}

function runtimeSearchDirectories(sourceDirectory) {
    const directories = [
        sourceDirectory,
        path.resolve(sourceDirectory, "..", "lib"),
        path.resolve(sourceDirectory, "..", "..", "lib"),
    ];
    const vendoredDirectory = vendoredIcuRuntimeDirectory();
    if (vendoredDirectory !== undefined) {
        directories.push(vendoredDirectory);
    }
    return directories;
}

function findRuntimeFile(sourceDirectory, runtime) {
    for (const directory of runtimeSearchDirectories(sourceDirectory)) {
        const candidate = path.join(directory, runtime);
        if (isFile(candidate)) {
            return candidate;
        }
    }
    throw new Error(`Required runtime file missing for ${executable}: ${runtime}`);
}

function stageServer() {
    const source = findServerPath();
    const sourceDirectory = path.dirname(source);
    fs.rmSync(serverDir, {
        recursive: true,
        force: true,
    });
    fs.rmSync(runtimeLibDir, {
        recursive: true,
        force: true,
    });
    fs.mkdirSync(serverDir, {
        recursive: true,
    });

    copyFile(source, path.join(serverDir, executable));
    if (process.platform === "win32") {
        for (const runtime of windowsRuntimeFiles) {
            const source = path.join(sourceDirectory, runtime);
            if (!isFile(source)) {
                throw new Error(`Required runtime file missing beside ${executable}: ${runtime}`);
            }
            copyFile(source, path.join(serverDir, runtime));
        }
    } else if (process.platform === "linux" || process.platform === "darwin") {
        fs.mkdirSync(runtimeLibDir, {
            recursive: true,
        });
        for (const runtime of runtimeFiles()) {
            const source = findRuntimeFile(sourceDirectory, runtime);
            copyFile(source, path.join(runtimeLibDir, runtime));
        }
    }
}

stageServer();
