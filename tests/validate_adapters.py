from __future__ import annotations

import json
import re
import sys
import tomllib
import xml.etree.ElementTree as ET
from pathlib import Path


SEMVER_PREFIX = re.compile(r"^\d+\.\d+(\.\d+)?")


ROOT = Path(__file__).resolve().parents[1]


def require_file(relative_path: str) -> Path:
    path = ROOT / relative_path
    if not path.is_file():
        raise AssertionError(f"missing required file: {relative_path}")
    return path


def require_text(relative_path: str, *needles: str) -> str:
    text = require_file(relative_path).read_text(encoding="utf-8")
    for needle in needles:
        if needle not in text:
            raise AssertionError(f"{relative_path} does not contain {needle!r}")
    return text


def load_json(relative_path: str):
    return json.loads(require_file(relative_path).read_text(encoding="utf-8"))


def load_toml(relative_path: str):
    return tomllib.loads(require_file(relative_path).read_text(encoding="utf-8"))


def parse_xml(relative_path: str) -> ET.Element:
    return ET.fromstring(require_file(relative_path).read_text(encoding="utf-8"))


def check_neovim() -> None:
    require_text(
        "adapters/neovim/lua/ultraviolet/init.lua",
        "function M.setup",
        "vim.lsp.config",
        "vim.lsp.start",
        "--stdio",
    )
    require_text(
        "adapters/neovim/lua/ultraviolet/server.lua",
        "ULTRAVIOLET_LSP_SERVER",
        "ULTRAVIOLET_TARGET_PROFILE",
        "LD_LIBRARY_PATH",
    )
    require_text("adapters/neovim/ftdetect/ultraviolet.lua", 'uv = "ultraviolet"')
    require_text("adapters/neovim/syntax/ultraviolet.vim", 'let b:current_syntax = "ultraviolet"')


def check_zed() -> None:
    extension = load_toml("adapters/zed/extension.toml")
    if extension["id"] != "ultraviolet":
        raise AssertionError("Zed extension id must be ultraviolet")
    if extension["language_servers"]["ultraviolet-lsp"]["languages"] != ["Ultraviolet"]:
        raise AssertionError("Zed language server must bind to Ultraviolet")
    if extension["grammars"]["ultraviolet"]["repository"] != "file://./tree-sitter-ultraviolet":
        raise AssertionError("Zed grammar must point at the local Tree-sitter grammar")

    cargo = load_toml("adapters/zed/Cargo.toml")
    zed_api = str(cargo["dependencies"]["zed_extension_api"])
    if not SEMVER_PREFIX.match(zed_api):
        raise AssertionError(f"Zed extension API version is not a version: {zed_api!r}")

    language = load_toml("adapters/zed/languages/ultraviolet/config.toml")
    if language["name"] != "Ultraviolet" or language["path_suffixes"] != ["uv"]:
        raise AssertionError("Zed language metadata must register .uv files")

    package = load_json("adapters/zed/tree-sitter-ultraviolet/package.json")
    if package["name"] != "tree-sitter-ultraviolet":
        raise AssertionError("Tree-sitter package name mismatch")

    tree_sitter = load_json("adapters/zed/tree-sitter-ultraviolet/tree-sitter.json")
    grammar = tree_sitter["grammars"][0]
    if grammar["scope"] != "source.ultraviolet" or grammar["file-types"] != ["uv"]:
        raise AssertionError("Tree-sitter grammar metadata must register source.ultraviolet .uv files")

    require_text(
        "adapters/zed/src/lib.rs",
        "language_server_command",
        "workspace_configuration",
        "ULTRAVIOLET_LSP_SERVER",
        "ULTRAVIOLET_TARGET_PROFILE",
        '"--stdio"',
    )
    require_text("adapters/zed/tree-sitter-ultraviolet/grammar.js", 'name: "ultraviolet"')


def check_sublime() -> None:
    settings = load_json("adapters/sublime-text/LSP-ultraviolet.sublime-settings")
    if settings["command"] != ["$server_path", "--stdio"]:
        raise AssertionError("Sublime command must use server_path and --stdio")
    if settings["selector"] != "source.ultraviolet":
        raise AssertionError("Sublime selector must target source.ultraviolet")

    commands = load_json("adapters/sublime-text/LSP-ultraviolet.sublime-commands")
    if not commands or commands[0]["command"] != "edit_settings":
        raise AssertionError("Sublime settings command is missing")

    require_text(
        "adapters/sublime-text/plugin.py",
        "class LspUltravioletPlugin",
        "ULTRAVIOLET_LSP_SERVER",
        "ULTRAVIOLET_TARGET_PROFILE",
        "PluginStartError",
        "bundled_server_candidates",
    )
    require_text(
        "adapters/sublime-text/Ultraviolet.sublime-syntax",
        "scope: source.ultraviolet",
        "file_extensions:",
        "- uv",
    )


def check_jetbrains() -> None:
    plugin = parse_xml("adapters/jetbrains/src/main/resources/META-INF/plugin.xml")
    dependencies = [node.text for node in plugin.findall("depends")]
    if "com.intellij.modules.platform" not in dependencies:
        raise AssertionError("JetBrains plugin must depend on platform module")
    lsp_dependencies = [
        node
        for node in plugin.findall("depends")
        if node.text == "com.intellij.modules.lsp"
    ]
    if not lsp_dependencies or lsp_dependencies[0].attrib.get("config-file") != "lsp.xml":
        raise AssertionError("JetBrains LSP dependency must load lsp.xml")

    if plugin.find("./extensions/fileTypeFactory") is not None:
        raise AssertionError("JetBrains plugin must not use deprecated fileTypeFactory registration")
    file_type = plugin.find("./extensions/fileType")
    if file_type is None:
        raise AssertionError("JetBrains fileType registration is missing")
    if (
        file_type.attrib.get("implementationClass")
        != "foundation.blacklight.ultraviolet.UltravioletFileType"
        or file_type.attrib.get("extensions") != "uv"
    ):
        raise AssertionError("JetBrains fileType registration must bind UltravioletFileType to .uv files")

    lsp = parse_xml("adapters/jetbrains/src/main/resources/META-INF/lsp.xml")
    provider = lsp.find("./extensions/platform.lsp.serverSupportProvider")
    if provider is None:
        raise AssertionError("JetBrains LSP support provider is missing")

    # Check that the IntelliJ platform target and compatibility bound are
    # declared without pinning the exact versions (which drift on every bump).
    require_text(
        "adapters/jetbrains/build.gradle.kts",
        "org.jetbrains.intellij.platform",
        "intellijIdea(",
        "sinceBuild =",
    )
    require_text(
        "adapters/jetbrains/src/main/kotlin/foundation/blacklight/ultraviolet/UltravioletLspServerSupportProvider.kt",
        "ProjectWideLspServerDescriptor",
        "GeneralCommandLine",
        '"--stdio"',
        "--target-profile",
    )
    require_text(
        "adapters/jetbrains/src/main/kotlin/foundation/blacklight/ultraviolet/UltravioletServerResolver.kt",
        "ULTRAVIOLET_LSP_SERVER",
        "PathEnvironmentVariableUtil.findInPath",
        "LD_LIBRARY_PATH",
        "resolveTargetProfile",
        "ULTRAVIOLET_TARGET_PROFILE",
    )


def check_vscode() -> None:
    manifest = load_json("adapters/vscode/package.json")
    contributes = manifest.get("contributes", {})

    languages = contributes.get("languages", [])
    uv_language = next(
        (language for language in languages if language.get("id") == "ultraviolet"),
        None,
    )
    if uv_language is None or uv_language.get("extensions") != [".uv"]:
        raise AssertionError("VS Code must register the ultraviolet language for .uv files")

    grammars = contributes.get("grammars", [])
    if not any(grammar.get("scopeName") == "source.ultraviolet" for grammar in grammars):
        raise AssertionError("VS Code must contribute the source.ultraviolet grammar")

    properties = contributes.get("configuration", {}).get("properties", {})
    for required_property in (
        "ultraviolet.languageServer.path",
        "ultraviolet.languageServer.targetProfile",
        "ultravioletLanguageServer.trace.server",
    ):
        if required_property not in properties:
            raise AssertionError(f"VS Code must expose {required_property}")

    require_text(
        "adapters/vscode/src/extension.ts",
        'language: "ultraviolet"',
        '"--stdio"',
        'configurationSection: "ultraviolet.languageServer"',
    )
    require_text(
        "adapters/vscode/src/serverResolver.ts",
        "ULTRAVIOLET_LSP_SERVER",
        "pathCandidates",
    )


def main() -> int:
    checks = [
        check_neovim,
        check_zed,
        check_sublime,
        check_jetbrains,
        check_vscode,
    ]
    for check in checks:
        check()
    print("adapter metadata validation passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
