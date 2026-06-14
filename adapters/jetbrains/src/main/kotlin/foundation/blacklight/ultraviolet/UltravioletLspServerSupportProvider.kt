package foundation.blacklight.ultraviolet

import com.intellij.execution.configurations.GeneralCommandLine
import com.intellij.openapi.project.Project
import com.intellij.openapi.vfs.VirtualFile
import com.intellij.platform.lsp.api.LspServerSupportProvider
import com.intellij.platform.lsp.api.ProjectWideLspServerDescriptor

class UltravioletLspServerSupportProvider : LspServerSupportProvider {
    override fun fileOpened(
        project: Project,
        file: VirtualFile,
        serverStarter: LspServerSupportProvider.LspServerStarter,
    ) {
        if (file.extension == "uv") {
            serverStarter.ensureServerStarted(UltravioletLspServerDescriptor(project))
        }
    }
}

private class UltravioletLspServerDescriptor(project: Project) :
    ProjectWideLspServerDescriptor(project, "Ultraviolet") {
    override fun isSupportedFile(file: VirtualFile): Boolean = file.extension == "uv"

    override fun createCommandLine(): GeneralCommandLine {
        val commandLine = GeneralCommandLine(UltravioletServerResolver.resolve(), "--stdio")
        val targetProfile = UltravioletServerResolver.resolveTargetProfile()
        if (targetProfile.isNotEmpty()) {
            commandLine.addParameters("--target-profile", targetProfile)
        }
        project.basePath?.let(commandLine::withWorkDirectory)
        UltravioletServerResolver.configureRuntimeEnvironment(commandLine)
        return commandLine
    }
}
