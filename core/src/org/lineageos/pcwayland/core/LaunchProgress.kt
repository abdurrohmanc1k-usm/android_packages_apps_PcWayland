package org.lineageos.pcwayland.core

/**
 * The Linux apps being opened: from the click until the app's first window maps, or [timeoutMs]. A second click on
 * an app that is still opening starts nothing, unless the app can run more than one copy.
 */
class LaunchProgress(private val timeoutMs: Long = TIMEOUT_MS) {
    private val startedAt = mutableMapOf<String, Long>()

    /** True when the launch of [shortcutId] should go on: it is not opening already, or [isRepeatable] (several copies are fine). */
    @Synchronized
    fun begin(shortcutId: String, isRepeatable: Boolean, nowMs: Long): Boolean {
        dropExpired(nowMs)
        if (shortcutId in startedAt && !isRepeatable) return false
        startedAt[shortcutId] = nowMs
        return true
    }

    /** The app of [shortcutId] has its window, or failed to start: true when it was opening. */
    @Synchronized
    fun finish(shortcutId: String): Boolean = startedAt.remove(shortcutId) != null

    private fun dropExpired(nowMs: Long) {
        startedAt.values.removeAll { nowMs - it > timeoutMs }
    }

    companion object {
        const val TIMEOUT_MS = 60_000L
    }
}
