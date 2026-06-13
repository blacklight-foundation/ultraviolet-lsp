use std::path::Path;

use zed_extension_api::{self as zed, serde_json::json, Result};

struct UltravioletExtension;

impl zed::Extension for UltravioletExtension {
    fn new() -> Self {
        Self
    }

    fn language_server_command(
        &mut self,
        _language_server_id: &zed::LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<zed::Command> {
        let command = resolve_server_path(worktree)?;
        let env = runtime_environment(worktree, &command);
        Ok(zed::Command {
            command,
            args: vec!["--stdio".to_string()],
            env,
        })
    }

    fn language_server_workspace_configuration(
        &mut self,
        _language_server_id: &zed::LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<Option<zed::serde_json::Value>> {
        Ok(target_profile(worktree).map(|profile| {
            json!({
                "targetProfile": profile,
                "ultraviolet": {
                    "languageServer": {
                        "targetProfile": profile
                    }
                }
            })
        }))
    }
}

fn resolve_server_path(worktree: &zed::Worktree) -> Result<String> {
    if let Some(path) = env_var(worktree, "ULTRAVIOLET_LSP_SERVER") {
        let trimmed = path.trim();
        if !trimmed.is_empty() {
            return Ok(trimmed.to_string());
        }
    }

    worktree
        .which("uv-lsp")
        .or_else(|| worktree.which("uv-lsp.exe"))
        .ok_or_else(|| {
            "Ultraviolet language server not found. Set ULTRAVIOLET_LSP_SERVER or put uv-lsp on PATH."
                .to_string()
        })
}

fn target_profile(worktree: &zed::Worktree) -> Option<String> {
    env_var(worktree, "ULTRAVIOLET_TARGET_PROFILE").and_then(|value| {
        let trimmed = value.trim();
        if trimmed.is_empty() {
            None
        } else {
            Some(trimmed.to_string())
        }
    })
}

fn env_var(worktree: &zed::Worktree, name: &str) -> Option<String> {
    worktree
        .shell_env()
        .into_iter()
        .find_map(|(key, value)| (key == name).then_some(value))
}

fn runtime_environment(worktree: &zed::Worktree, command: &str) -> Vec<(String, String)> {
    let mut env = worktree.shell_env();
    let (os, _) = zed::current_platform();
    if matches!(os, zed::Os::Windows) {
        return env;
    }

    let Some(parent) = Path::new(command).parent() else {
        return env;
    };
    let Some(prefix) = parent.parent() else {
        return env;
    };

    let runtime_dir = prefix.join("lib");
    let runtime_value = runtime_dir.to_string_lossy().to_string();
    let key = match os {
        zed::Os::Mac => "DYLD_LIBRARY_PATH",
        zed::Os::Linux => "LD_LIBRARY_PATH",
        zed::Os::Windows => return env,
    };

    if let Some((_, value)) = env.iter_mut().find(|(name, _)| name == key) {
        if value.is_empty() {
            *value = runtime_value;
        } else {
            *value = format!("{runtime_value}:{value}");
        }
    } else {
        env.push((key.to_string(), runtime_value));
    }
    env
}

zed::register_extension!(UltravioletExtension);
