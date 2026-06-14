package foundation.blacklight.ultraviolet

import com.intellij.openapi.application.ApplicationManager
import com.intellij.openapi.components.PersistentStateComponent
import com.intellij.openapi.components.Service
import com.intellij.openapi.components.State
import com.intellij.openapi.components.Storage

@Service(Service.Level.APP)
@State(name = "UltravioletSettings", storages = [Storage("ultraviolet.xml")])
class UltravioletSettings : PersistentStateComponent<UltravioletSettings.State> {
    data class State(
        var serverPath: String = "",
        var targetProfile: String = "",
    )

    private var currentState = State()

    override fun getState(): State = currentState

    override fun loadState(state: State) {
        currentState = state
    }

    companion object {
        val instance: UltravioletSettings
            get() = ApplicationManager.getApplication().getService(UltravioletSettings::class.java)
    }
}
