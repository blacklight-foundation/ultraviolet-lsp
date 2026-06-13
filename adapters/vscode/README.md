# Ultraviolet VS Code Adapter

VS Code adapter for the editor-agnostic `uv-lsp` server.

The extension starts the Ultraviolet language server over stdio for `.uv`
documents. `npm run package` stages the local `uv-lsp` build and the platform
runtime libraries required by that server into the VSIX. Configure
`ultraviolet.languageServer.path` when using an external server build instead.
The adapter forwards `ultraviolet.languageServer.targetProfile` changes to the
server over LSP configuration notifications.
