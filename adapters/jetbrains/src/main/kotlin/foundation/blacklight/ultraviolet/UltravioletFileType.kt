package foundation.blacklight.ultraviolet

import com.intellij.openapi.fileTypes.LanguageFileType
import com.intellij.openapi.util.NlsContexts
import javax.swing.Icon

object UltravioletFileType : LanguageFileType(UltravioletLanguage) {
    override fun getName(): String = "Ultraviolet"

    override fun getDescription(): @NlsContexts.Label String = "Ultraviolet source file"

    override fun getDefaultExtension(): String = "uv"

    override fun getIcon(): Icon? = null
}
