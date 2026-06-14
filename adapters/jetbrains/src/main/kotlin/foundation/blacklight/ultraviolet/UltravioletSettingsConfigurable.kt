package foundation.blacklight.ultraviolet

import com.intellij.openapi.options.Configurable
import java.awt.GridBagConstraints
import java.awt.GridBagLayout
import java.awt.Insets
import javax.swing.JComponent
import javax.swing.JLabel
import javax.swing.JPanel
import javax.swing.JTextField

class UltravioletSettingsConfigurable : Configurable {
    private var serverPathField: JTextField? = null
    private var targetProfileField: JTextField? = null

    override fun getDisplayName(): String = "Ultraviolet"

    override fun createComponent(): JComponent {
        val serverPath = JTextField()
        val targetProfile = JTextField()
        serverPathField = serverPath
        targetProfileField = targetProfile

        val panel = JPanel(GridBagLayout())
        val labelConstraints = GridBagConstraints().apply {
            gridx = 0
            anchor = GridBagConstraints.WEST
            insets = Insets(0, 0, 4, 8)
        }
        val fieldConstraints = GridBagConstraints().apply {
            gridx = 1
            weightx = 1.0
            fill = GridBagConstraints.HORIZONTAL
            insets = Insets(0, 0, 4, 0)
        }

        labelConstraints.gridy = 0
        fieldConstraints.gridy = 0
        panel.add(JLabel("Language server path:"), labelConstraints)
        panel.add(serverPath, fieldConstraints)

        labelConstraints.gridy = 1
        fieldConstraints.gridy = 1
        panel.add(JLabel("Target profile:"), labelConstraints)
        panel.add(targetProfile, fieldConstraints)
        return panel
    }

    override fun isModified(): Boolean {
        val state = UltravioletSettings.instance.state
        return serverPathField?.text.orEmpty() != state.serverPath ||
            targetProfileField?.text.orEmpty() != state.targetProfile
    }

    override fun apply() {
        val state = UltravioletSettings.instance.state
        state.serverPath = serverPathField?.text.orEmpty().trim()
        state.targetProfile = targetProfileField?.text.orEmpty().trim()
    }

    override fun reset() {
        val state = UltravioletSettings.instance.state
        serverPathField?.text = state.serverPath
        targetProfileField?.text = state.targetProfile
    }

    override fun disposeUIResources() {
        serverPathField = null
        targetProfileField = null
    }
}
