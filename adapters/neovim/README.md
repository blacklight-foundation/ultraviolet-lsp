# Ultraviolet Neovim Adapter

This adapter is a Neovim runtimepath plugin for `uv-lsp`.

Install this directory with your plugin manager, then enable it:

```lua
require("ultraviolet").setup()
```

The adapter registers `.uv` files as `ultraviolet`, starts `uv-lsp --stdio`,
and forwards an optional target profile through LSP workspace settings.

Server resolution order:

1. `setup({ server_path = "/absolute/path/to/uv-lsp" })`
2. `ULTRAVIOLET_LSP_SERVER`
3. `uv-lsp` on `PATH`

Target profile resolution order:

1. `setup({ target_profile = "x86_64-sysv" })`
2. `ULTRAVIOLET_TARGET_PROFILE`

Neovim 0.11 and newer use `vim.lsp.config()` and `vim.lsp.enable()`. Older
Neovim versions use `vim.lsp.start()` on `FileType` for `ultraviolet` buffers.
