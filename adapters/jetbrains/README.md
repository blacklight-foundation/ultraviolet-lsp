# Ultraviolet JetBrains Adapter

This adapter is a JetBrains Platform plugin project. It registers `.uv` files
and starts `uv-lsp --stdio` through the IntelliJ Platform LSP API.

Server resolution order:

1. `Languages & Frameworks | Ultraviolet | Language server path`
2. `ULTRAVIOLET_LSP_SERVER`
3. `uv-lsp` on `PATH`

Build the plugin from this directory with Gradle:

```powershell
gradle buildPlugin
```

The IntelliJ LSP API is loaded from `META-INF/lsp.xml` through the optional
`com.intellij.modules.lsp` dependency. File type registration remains available
even in IDE products where that module is absent.
