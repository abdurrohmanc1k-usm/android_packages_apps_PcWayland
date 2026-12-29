package org.lineageos.pcwayland

import android.content.Context

/**
 * Whether the Linux apps of a container may use the camera: asked once per container (PortalActivity, through
 * [LinuxPortal.askCamera]) and kept for this Android user. pc-camera's streams and the Camera portal's question both
 * wait for it; the questions of one container asked meanwhile share the one dialog. Only a button is kept: a dialog
 * dismissed without one counts as "no" this time and asks again the next.
 */
class LinuxCameraAccess(private val app: WaylandApp) {
    private val prefs = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
    private val lock = Any()
    private val asking = HashMap<String, MutableList<(Boolean) -> Unit>>() // container -> who waits for its answer

    /** The answer kept for [container]; null when none was given (or it was forgotten). */
    fun decisionOf(container: String): Boolean? = prefs.takeIf { it.contains(container) }?.getBoolean(container, false)

    /** LinuxAppInfoActivity: another answer for [container]; a "no" closes the camera its apps have open. */
    fun setDecision(container: String, isAllowed: Boolean) {
        prefs.edit().putBoolean(container, isAllowed).apply()
        if (!isAllowed) app.camera.stopContainer(container)
    }

    /** [then] gets the answer for [peer]'s container: at once when it is kept, else once the person answers. */
    fun ask(peer: BridgePeer, appId: String, then: (Boolean) -> Unit) {
        decisionOf(peer.container)?.let { return then(it) }
        val isFirst = synchronized(lock) {
            val waiting = asking.getOrPut(peer.container) { mutableListOf() }
            waiting.add(then)
            waiting.size == 1
        }
        if (isFirst) app.portal.askCamera(peer, appId) { chosen -> onAnswer(peer.container, chosen) }
    }

    private fun onAnswer(container: String, chosen: Boolean?) {
        chosen?.let { prefs.edit().putBoolean(container, it).apply() }
        val waiting = synchronized(lock) { asking.remove(container).orEmpty() }
        waiting.forEach { it(chosen == true) }
    }

    private companion object {
        const val PREFS = "linux_camera"
    }
}
