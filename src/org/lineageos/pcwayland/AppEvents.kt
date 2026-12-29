package org.lineageos.pcwayland

import android.net.LocalSocket
import android.util.Log
import org.lineageos.pcwayland.core.DaemonClient
import org.lineageos.pcwayland.core.DaemonResult

/**
 * pc-containerd's `watch_apps` on a connection of its own (PROTOCOL.md; README, "Launcher entries"): tells [listener]
 * when the watch begins, which container's apps changed, and when the watch ends. When it ends it connects again
 * after a pause, and [listener] polls meanwhile. A daemon without the watch (`bad_request`) is not asked again:
 * polling stays. Runs on a thread of its own; the listener is called on it.
 */
class AppEvents(private val listener: Listener) {
    interface Listener {
        fun onWatching()
        fun onAppsChanged(container: String)
        fun onWatchEnded()
    }

    @Volatile
    private var isStopped = false

    @Volatile
    private var socket: LocalSocket? = null

    private val thread = Thread({ watchLoop() }, "app-events")

    fun start() = thread.start()

    /** Ends the watch: closing the connection wakes the blocked read. */
    fun stop() {
        isStopped = true
        runCatching { socket?.close() }
        thread.interrupt()
    }

    private fun watchLoop() {
        while (!isStopped) {
            val code = watchOnce()
            listener.onWatchEnded()
            val pauseMs = if (code in RETRY_MS_BY_CODE) RETRY_MS_BY_CODE[code] else RETRY_MS
            if (pauseMs == null) {
                Log.i(TAG, "app events: $code, polling instead")
                return
            }
            if (!pause(pauseMs)) return
        }
    }

    // The failure code that ended this watch.
    private fun watchOnce(): String {
        val connection = DaemonConnection.open() ?: return DaemonClient.UNREACHABLE
        socket = connection
        if (isStopped) runCatching { connection.close() }
        return try {
            val result = LocalSocketTransport(connection).use { transport ->
                DaemonClient(transport).watchApps({ listener.onWatching() }) { container, _ -> listener.onAppsChanged(container) }
            }
            (result as? DaemonResult.Failed)?.code ?: DaemonClient.UNREACHABLE
        } finally {
            socket = null
            runCatching { connection.close() }
        }
    }

    private fun pause(ms: Long): Boolean = try {
        Thread.sleep(ms)
        !isStopped
    } catch (e: InterruptedException) {
        false
    }

    private companion object {
        const val TAG = "PcWayland"
        const val RETRY_MS = 5_000L

        /** How long to wait before watching again, by the code that ended the watch; null: never (an older daemon). */
        val RETRY_MS_BY_CODE: Map<String, Long?> = mapOf(
            DaemonClient.BAD_REQUEST to null,
            DaemonClient.IO to 60_000L,
        )
    }
}
