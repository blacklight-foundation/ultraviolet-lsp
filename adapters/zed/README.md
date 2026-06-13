# Ultraviolet Zed Extension

This is a Zed language extension for Ultraviolet. It contributes:

- `.uv` language metadata
- a compact Tree-sitter grammar for editor tokenization
- `uv-lsp --stdio` startup through the Zed extension API

Install it in Zed with `zed: install dev extension` and select this
`adapters/zed` directory.

Server resolution order:

1. `ULTRAVIOLET_LSP_SERVER`
2. `uv-lsp` on the Zed worktree `PATH`
3. `uv-lsp.exe` on the Zed worktree `PATH`

Set `ULTRAVIOLET_TARGET_PROFILE` to forward a target profile through
`workspace/configuration`.
