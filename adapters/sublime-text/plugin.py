from __future__ import annotations

import os
import shutil
import sys
from pathlib import Path
from typing import Optional
from typing import final

from LSP.plugin import LspPlugin
from LSP.plugin import OnPreStartContext
from LSP.plugin import PluginStartError


@final
class LspUltravioletPlugin(LspPlugin):
    @classmethod
    def on_pre_start_async(cls, context: OnPreStartContext) -> None:
        server_path = resolve_server_path(context)
        context.variables["server_path"] = server_path
        configure_runtime_environment(context, server_path)
        configure_target_profile(context)


def plugin_loaded() -> None:
    LspUltravioletPlugin.register()


def plugin_unloaded() -> None:
    LspUltravioletPlugin.unregister()


def resolve_server_path(context: OnPreStartContext) -> str:
    configured = str(context.configuration.root_settings.get("server_path", "")).strip()
    if configured:
        resolved = resolve_configured_server_path(configured)
        if resolved:
            return resolved
        raise PluginStartError(
            "Configured Ultraviolet language server path does not exist or is not executable: "
            + configured
        )

    environment_path = os.environ.get("ULTRAVIOLET_LSP_SERVER", "").strip()
    if environment_path:
        path = Path(environment_path).expanduser()
        if path.is_file():
            return str(path)
        raise PluginStartError(
            "ULTRAVIOLET_LSP_SERVER does not exist or is not a file: "
            + environment_path
        )

    for candidate in bundled_server_candidates():
        if candidate.is_file():
            return str(candidate)

    discovered = shutil.which("uv-lsp") or shutil.which(server_executable_name())
    if discovered:
        return discovered

    raise PluginStartError(
        "Ultraviolet language server not found. Set server_path, "
        "ULTRAVIOLET_LSP_SERVER, or put uv-lsp on PATH."
    )


def server_executable_name() -> str:
    return "uv-lsp.exe" if sys.platform == "win32" else "uv-lsp"


def bundled_server_candidates() -> list[Path]:
    plugin_directory = Path(__file__).resolve().parent
    repository_root = plugin_directory.parent.parent
    name = server_executable_name()
    return [
        plugin_directory / "server" / name,
        repository_root / "build" / "out" / "Release" / name,
        repository_root / "build" / "out" / "Debug" / name,
    ]


def resolve_configured_server_path(configured: str) -> Optional[str]:
    configured_path = Path(configured).expanduser()
    if configured_path.is_file():
        return str(configured_path)
    if configured_path.parent != Path("."):
        return None
    return shutil.which(configured)


def configure_runtime_environment(context: OnPreStartContext, server_path: str) -> None:
    if sys.platform == "win32":
        return

    runtime_directory = Path(server_path).resolve().parent.parent / "lib"
    if not runtime_directory.is_dir():
        return

    name = "DYLD_LIBRARY_PATH" if sys.platform == "darwin" else "LD_LIBRARY_PATH"
    current = context.configuration.env.get(name) or os.environ.get(name, "")
    context.configuration.env[name] = (
        str(runtime_directory)
        if not current
        else str(runtime_directory) + os.pathsep + current
    )


def configure_target_profile(context: OnPreStartContext) -> None:
    configured = str(context.configuration.root_settings.get("target_profile", "")).strip()
    target_profile = configured or os.environ.get("ULTRAVIOLET_TARGET_PROFILE", "").strip()
    if not target_profile:
        return

    context.configuration.settings["targetProfile"] = target_profile
    context.configuration.settings["ultraviolet"] = {
        "languageServer": {
            "targetProfile": target_profile,
        },
    }
