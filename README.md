# Ultraviolet LSP

`uv-lsp` is the editor-agnostic Language Server Protocol implementation for the
Ultraviolet programming language.

This repository owns the editor-neutral server and thin editor adapters. The
compiler, language specification, diagnostics, parser, resolver, type checker,
and semantic facts remain owned by `blacklight-foundation/ultraviolet`.

## Repository Layout

- `include/ultraviolet/lsp`: public server headers owned by this repository.
- `src/lsp`: LSP protocol, JSON-RPC, diagnostics, semantic tokens, and server
  implementation.
- `adapters/vscode`: VS Code adapter that registers `.uv` files and starts `uv-lsp`.
- `adapters/neovim`: Neovim runtimepath plugin for `.uv` buffers and built-in LSP.
- `adapters/zed`: Zed extension with language metadata, Tree-sitter tokenization, and LSP startup.
- `adapters/sublime-text`: Sublime Text 4 syntax package and `LSP-ultraviolet` helper package.
- `adapters/jetbrains`: JetBrains Platform plugin project using the IntelliJ LSP API.
- `tests`: protocol-level tests that drive `uv-lsp` over stdio.

## Building

Place this repository beside the compiler checkout:

```text
BlacklightFoundation/
  ultraviolet/
  ultraviolet-lsp/
```

Configure with a sibling Ultraviolet build directory:

```powershell
cmake -S . -B build `
  -DULTRAVIOLET_REPO=../ultraviolet `
  -DULTRAVIOLET_BUILD_DIR=../ultraviolet/Bootstrap/Ultraviolet/build/windows
cmake --build build --config Release --target uv-lsp
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix install
```

The server runs over stdio:

```powershell
install/bin/uv-lsp.exe --stdio
```

## Implemented LSP Surface

The server is editor-agnostic and currently implements:

- workspace folders, pre-operation and post-operation workspace file requests,
  watched-file registration, and workspace symbol search/resolve
- initial and live target-profile configuration through `workspace/configuration`
  and `workspace/didChangeConfiguration`
- request-cancellation notification handling, pre-initialize notification
  dropping, and post-shutdown request rejection using standard LSP error codes
- JSON-RPC parse-error and invalid-message replies without dropping the session
- pre-initialize and duplicate-initialize request rejection
- standard `$/setTrace` handling with `$/logTrace` notifications
- incremental text document synchronization with non-incrementing-version and
  invalid-range rejection
- explicit UTF-16 LSP position encoding with initialize-time rejection for
  clients that advertise only unsupported position encodings
- versioned publish diagnostics and pull diagnostics with result-id caching
- client refresh requests for diagnostics, semantic tokens, CodeLens, and inlay
  hints after reanalysis
- nested hierarchical document symbols, legacy document symbols, and document highlights
- signature-aware hover, declaration, definition, implementation, and type
  definition with location-link support
- class type hierarchy prepare, supertypes, and subtypes
- symbol monikers
- precise document links with resolve-time tooltips, hover, and navigation for
  resolved module imports
- references
- reference CodeLens with resolve-time locations and a server-owned command id
  for adapter mapping
- linked editing ranges for local symbols
- completion with range-aware edits, module path and imported item candidates,
  snippet-aware callable inserts, and symbol-backed item resolution
- filtered quick-fix code actions with resolve support from compiler diagnostics
- prepare rename and workspace rename edits
- prepare, incoming, and outgoing call hierarchy
- signature help
- inlay hints with resolve-time tooltips
- document, save-time, range, and on-type formatting
- full, delta, and range semantic tokens
- folding ranges
- selection ranges

## Adapter Boundary

The server speaks JSON-RPC/LSP over stdio and does not depend on any editor API.
Editor integrations belong under `adapters/<editor>` and should only adapt an
editor's extension model to `uv-lsp --stdio`.

## VS Code Adapter

Build and package the adapter from `adapters/vscode`:

```powershell
npm ci
npm run package
```

On Linux and macOS, run `cmake --install` first so the package stages the
installed server binary and sibling ICU runtime files.

The extension resolves the server in this order:

- `ultraviolet.languageServer.path`
- `ULTRAVIOLET_LSP_SERVER`
- a bundled `server/uv-lsp` executable inside the extension
- local repository build outputs such as `build/out/Release/uv-lsp.exe`

The extension forwards `ultraviolet.languageServer.targetProfile` through LSP
workspace configuration. Changing that setting does not restart the server.

## Neovim Adapter

Install `adapters/neovim` with a Neovim plugin manager and enable it:

```lua
require("ultraviolet").setup()
```

The adapter registers `.uv` files, starts `uv-lsp --stdio`, and forwards an
optional target profile from `setup({ target_profile = "..." })` or
`ULTRAVIOLET_TARGET_PROFILE`.

Server resolution order:

- `setup({ server_path = "/absolute/path/to/uv-lsp" })`
- `ULTRAVIOLET_LSP_SERVER`
- `uv-lsp` on `PATH`

## Zed Adapter

Install `adapters/zed` with `zed: install dev extension`. The extension
contributes Ultraviolet language metadata, a compact Tree-sitter grammar for
editor tokenization, and a Rust extension entry point that starts
`uv-lsp --stdio`.

Server resolution order:

- `ULTRAVIOLET_LSP_SERVER`
- `uv-lsp` or `uv-lsp.exe` on the Zed worktree `PATH`

Set `ULTRAVIOLET_TARGET_PROFILE` to forward a target profile through
`workspace/configuration`.

## Sublime Text Adapter

Install Sublime Text's `LSP` package, then copy or symlink
`adapters/sublime-text` into Sublime's `Packages` directory as
`LSP-ultraviolet`.

The package contributes `.uv` syntax registration, starts `uv-lsp --stdio`, and
provides `Preferences: LSP-ultraviolet Settings`.

Server resolution order:

- `server_path` in `LSP-ultraviolet.sublime-settings`
- `ULTRAVIOLET_LSP_SERVER`
- `uv-lsp` on `PATH`

## JetBrains Adapter

Build the plugin from `adapters/jetbrains`:

```powershell
gradle buildPlugin
```

The plugin registers `.uv` files and starts `uv-lsp --stdio` through the
IntelliJ Platform LSP API when the `com.intellij.modules.lsp` module is
available.

Server resolution order:

- `Languages & Frameworks | Ultraviolet | Language server path`
- `ULTRAVIOLET_LSP_SERVER`
- `uv-lsp` on `PATH`
