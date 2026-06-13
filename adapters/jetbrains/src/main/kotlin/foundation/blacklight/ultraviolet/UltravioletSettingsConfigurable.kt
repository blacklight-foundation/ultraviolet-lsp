package foundation.blacklight.ultraviolet

import com.intellij.openapi.options.Configurable
import java.awt.BorderLayout
import javax.swing.JComponent
import javax.swing.JLabel
import javax.swing.JPanel
import javax.swing.JTextField

class UltravioletSettingsConfigurable : Configurable {
    private var serverPathField: JTextField? = null

    override fun getDisplayName(): String = "Ultraviolet"

    override fun createComponent(): JComponent {
        val field = JTextField()
        serverPathField = field

        val panel = JPanel(BorderLayout(8, 0))
        panel.add(JLabel("Language server path:"), BorderLayout.WEST)
        panel.add(field, BorderLayout.CENTER)
        return panel
    }

    override fun isModified(): Boolean {
        return serverPathField?.text.orEmpty() != UltravioletSettings.instance.state.serverPath
    }

    override fun apply() {
        UltravioletSettings.instance.state.serverPath = serverPathField?.text.orEmpty().trim()
    }

    override fun reset() {
        serverPathField?.text = UltravioletSettings.instance.state.serverPath
    }

    override fun disposeUIResources() {
        serverPathField = null
    }
}
