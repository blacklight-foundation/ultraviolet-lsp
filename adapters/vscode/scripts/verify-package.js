const fs = require("fs");
const path = require("path");

const adapterRoot = path.resolve(__dirname, "..");

function packagePath() {
    const explicitPath = process.argv[2];
    if (explicitPath !== undefined && explicitPath.trim().length > 0) {
        return path.resolve(explicitPath);
    }

    const manifest = JSON.parse(
        fs.readFileSync(path.join(adapterRoot, "package.json"), "utf8")
    );
    return path.join(adapterRoot, `${manifest.name}-${manifest.version}.vsix`);
}

function findEndOfCentralDirectory(buffer) {
    const signature = 0x06054b50;
    const minimumOffset = Math.max(0, buffer.length - 65557);
    for (let offset = buffer.length - 22; offset >= minimumOffset; --offset) {
        if (buffer.readUInt32LE(offset) === signature) {
            return offset;
        }
    }
    throw new Error("VSIX central directory was not found");
}

function zipEntries(vsixPath) {
    const buffer = fs.readFileSync(vsixPath);
    const endOfCentralDirectory = findEndOfCentralDirectory(buffer);
    const centralDirectorySize = buffer.readUInt32LE(endOfCentralDirectory + 12);
    const centralDirectoryOffset = buffer.readUInt32LE(endOfCentralDirectory + 16);
    const centralDirectoryEnd = centralDirectoryOffset + centralDirectorySize;
    const entries = new Set();
    let offset = centralDirectoryOffset;

    while (offset < centralDirectoryEnd) {
        if (buffer.readUInt32LE(offset) !== 0x02014b50) {
            throw new Error(`Invalid VSIX central directory at byte ${offset}`);
        }
        const fileNameLength = buffer.readUInt16LE(offset + 28);
        const extraLength = buffer.readUInt16LE(offset + 30);
        const commentLength = buffer.readUInt16LE(offset + 32);
        const fileNameStart = offset + 46;
        const fileNameEnd = fileNameStart + fileNameLength;
        entries.add(buffer.toString("utf8", fileNameStart, fileNameEnd));
        offset = fileNameEnd + extraLength + commentLength;
    }

    return entries;
}

function platformRuntimeEntries() {
    if (process.platform === "win32") {
        return [
            "extension/server/uv-lsp.exe",
            "extension/server/icudt72.dll",
            "extension/server/icuin72.dll",
            "extension/server/icuuc72.dll",
        ];
    }
    if (process.platform === "linux") {
        return [
            "extension/server/uv-lsp",
            "extension/lib/libicui18n.so.72",
            "extension/lib/libicuuc.so.72",
            "extension/lib/libicudata.so.72",
            "extension/lib/icudt72l.dat",
        ];
    }
    if (process.platform === "darwin") {
        return [
            "extension/server/uv-lsp",
            "extension/lib/libicui18n.72.dylib",
            "extension/lib/libicuuc.72.dylib",
            "extension/lib/libicudata.72.dylib",
        ];
    }
    return ["extension/server/uv-lsp"];
}

function requireEntries(entries, requiredEntries) {
    const missing = requiredEntries.filter(entry => !entries.has(entry));
    if (missing.length > 0) {
        throw new Error(`VSIX is missing required entries: ${missing.join(", ")}`);
    }
}

function rejectEntries(entries, rejectedPrefixes) {
    const rejected = [...entries].filter(entry =>
        rejectedPrefixes.some(prefix => entry.startsWith(prefix))
    );
    if (rejected.length > 0) {
        throw new Error(`VSIX contains development-only entries: ${rejected.join(", ")}`);
    }
}

function main() {
    const vsixPath = packagePath();
    if (!fs.statSync(vsixPath).isFile()) {
        throw new Error(`VSIX package does not exist: ${vsixPath}`);
    }

    const entries = zipEntries(vsixPath);
    requireEntries(entries, [
        "extension/package.json",
        "extension/LICENSE.md",
        "extension/readme.md",
        "extension/language-configuration.json",
        "extension/out/extension.js",
        "extension/syntaxes/ultraviolet.tmLanguage.json",
        ...platformRuntimeEntries(),
    ]);
    rejectEntries(entries, [
        "extension/src/",
        "extension/scripts/",
        "extension/test/",
        "extension/out/test/",
        "extension/out/serverResolver.test",
        "extension/node_modules/",
        "extension/package-lock.json",
    ]);
    console.log(`verified ${path.relative(adapterRoot, vsixPath)}`);
}

try {
    main();
} catch (error) {
    console.error(error instanceof Error ? error.message : error);
    process.exit(1);
}
