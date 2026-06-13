# Ultraviolet Sublime Text Adapter

This adapter is an `LSP-ultraviolet` helper package for Sublime Text 4.

Install the Sublime `LSP` package, then copy or symlink this directory into
Sublime's `Packages` directory as `LSP-ultraviolet`.

The package contributes:

- `.uv` syntax registration with `source.ultraviolet`
- an LSP helper package that starts `uv-lsp --stdio`
- a settings command for the language server path and target profile

Server resolution order:

1. `server_path` in `LSP-ultraviolet.sublime-settings`
2. `ULTRAVIOLET_LSP_SERVER`
3. `uv-lsp` on `PATH`

Target profile resolution order:

1. `target_profile` in `LSP-ultraviolet.sublime-settings`
2. `ULTRAVIOLET_TARGET_PROFILE`
