package org.lineageos.pcwayland

import android.content.Context
import android.content.Intent
import android.util.Log
import org.lineageos.pcwayland.core.DaemonResult
import org.lineageos.pcwayland.core.MicChoice
import java.util.concurrent.ConcurrentHashMap

/**
 * Whether a container's Linux apps get Android's microphone: pc-containerd keeps the person's choice per container
 * (`container_options`, `microphone`: allow, the default, ask or deny). With ask, the person is asked once
 * ([MicQuestionActivity]) and the answer is kept as allow or deny, so it is never asked again.
 */
class MicAccess(private val context: Context) {
    // The last choice read for each container: used while the daemon cannot be reached.
    private val choices = ConcurrentHashMap<String, String>()

    // The person's answers in this process: they hold while the daemon still says ask (not saved yet, or it failed).
    private val answers = ConcurrentHashMap<String, String>()

    // Containers asked in this process; a question closed without an answer is not shown again until a restart.
    private val asked: MutableSet<String> = ConcurrentHashMap.newKeySet()

    /** Reads [container]'s choice from the daemon (blocks: call it on a microphone thread); asks once for ask. */
    fun decide(container: String): MicChoice.Decision {
        val read = DaemonConnection.withClient { client ->
            (client.containers() as? DaemonResult.Ok)?.value?.firstOrNull { it.name == container }?.microphone
        }
        read?.let { choices[container] = it }
        val known = read ?: choices[container]
        val decision = MicChoice.decisionOf(answers[container]?.takeIf { known == MicChoice.ASK } ?: known)
        if (decision == MicChoice.Decision.ASK) ask(container)
        return decision
    }

    /** The person's answer ([MicQuestionActivity]): kept by the daemon, used at once. */
    fun onAnswer(container: String, isAllowed: Boolean) {
        val choice = ANSWERS.getValue(isAllowed)
        answers[container] = choice
        Thread {
            val saved = DaemonConnection.withClient { it.saveMicrophone(container, choice) }
            if (saved !is DaemonResult.Ok) Log.w(TAG, "mic: could not save $choice for $container: $saved")
        }.start()
    }

    private fun ask(container: String) {
        if (!asked.add(container)) return
        runCatching { context.startActivity(MicQuestionActivity.intentOf(context, container).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
            .onFailure { Log.w(TAG, "mic: cannot ask for $container: ${it.message}") }
    }

    private companion object {
        const val TAG = "PcWayland"
        val ANSWERS = mapOf(true to MicChoice.ALLOW, false to MicChoice.DENY)
    }
}
