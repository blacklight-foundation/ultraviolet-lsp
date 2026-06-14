# Shapes — Ultraviolet LSP sample project

A small, self-contained Ultraviolet library used to exercise and demonstrate the
`uv-lsp` language server. It type-checks cleanly (`uvc build Source/Main.uv
--check` succeeds) and spans two modules so cross-module features have something
to resolve.

## Layout

```
examples/shapes/
├─ Ultraviolet.toml          # library manifest (assembly "Shapes")
├─ Source/
│  ├─ Main.uv                # module Shapes: records, enums, procedures
│  └─ Geometry/Main.uv       # module Geometry: arithmetic helpers
└─ validate_lsp.py           # drives uv-lsp and checks core features
```

`Source/Main.uv` imports `Geometry::rectangleArea` / `rectanglePerimeter`, so
go-to-definition, hover, and document links cross the module boundary.

## Open it in an editor

Open the `examples/shapes` folder in any editor that has an Ultraviolet adapter
installed (VS Code, Neovim, Zed, Sublime Text, or a JetBrains IDE) and edit
`Source/Main.uv`. You should get diagnostics, hover, completion, go-to-def,
references, document/workspace symbols, semantic highlighting, call/type
hierarchy, rename, signature help, and inlay hints.

## Validate from the command line

```sh
python examples/shapes/validate_lsp.py path/to/uv-lsp
```

If no path is given the script looks for the binary under the repository's
`build-ninja/` or `build/` output directories. It launches the server, opens the
project, waits for the background analysis to index it, and checks the major LSP
features, exiting non-zero if any check fails. It also opens a throwaway project
that pins **no** `[toolchain] target_profile` to confirm the server's
host-default fallback still produces a symbol index.

## Note on target profiles

The manifest pins `target_profile = "x86_64-win64"` so analysis is deterministic.
A project that omits it still works: the language server falls back to the host's
native target profile so navigation and symbols are available out of the box. An
explicit profile (manifest `[toolchain] target_profile`, the editor's
`ultraviolet.languageServer.targetProfile` setting, or `--target-profile`) takes
precedence when present.
