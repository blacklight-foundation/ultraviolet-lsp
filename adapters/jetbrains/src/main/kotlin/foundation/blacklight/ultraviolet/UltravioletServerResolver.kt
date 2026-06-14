package foundation.blacklight.ultraviolet

import com.intellij.execution.ExecutionException
import com.intellij.execution.configurations.GeneralCommandLine
import com.intellij.execution.configurations.PathEnvironmentVariableUtil
import com.intellij.openapi.util.SystemInfo
import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.pathString

object UltravioletServerResolver {
    fun resolve(): String {
        val configured = UltravioletSettings.instance.state.serverPath.trim()
        if (configured.isNotEmpty()) {
            val path = Path.of(configured)
            if (Files.isRegularFile(path)) {
                return path.pathString
            }
            throw ExecutionException(
                "Configured Ultraviolet language server path does not exist or is not a file: $configured"
            )
        }

        val environmentPath = System.getenv("ULTRAVIOLET_LSP_SERVER")?.trim().orEmpty()
        if (environmentPath.isNotEmpty()) {
            val path = Path.of(environmentPath)
            if (Files.isRegularFile(path)) {
                return path.pathString
            }
            throw ExecutionException(
                "ULTRAVIOLET_LSP_SERVER does not exist or is not a file: $environmentPath"
            )
        }

        val executable = if (SystemInfo.isWindows) "uv-lsp.exe" else "uv-lsp"
        PathEnvironmentVariableUtil.findInPath(executable)?.let {
            return it.absolutePath
        }

        throw ExecutionException(
            "Ultraviolet language server not found. Configure a path, set ULTRAVIOLET_LSP_SERVER, or put uv-lsp on PATH."
        )
    }

    fun resolveTargetProfile(): String {
        val configured = UltravioletSettings.instance.state.targetProfile.trim()
        if (configured.isNotEmpty()) {
            return configured
        }
        return System.getenv("ULTRAVIOLET_TARGET_PROFILE")?.trim().orEmpty()
    }

    fun configureRuntimeEnvironment(commandLine: GeneralCommandLine) {
        if (SystemInfo.isWindows) {
            return
        }

        val executable = Path.of(commandLine.exePath)
        val runtimeDirectory = executable.parent?.parent?.resolve("lib") ?: return
        if (!Files.isDirectory(runtimeDirectory)) {
            return
        }

        val variable = if (SystemInfo.isMac) "DYLD_LIBRARY_PATH" else "LD_LIBRARY_PATH"
        val current = commandLine.environment[variable].orEmpty()
        commandLine.environment[variable] =
            if (current.isEmpty()) runtimeDirectory.pathString else runtimeDirectory.pathString + java.io.File.pathSeparator + current
    }
}
