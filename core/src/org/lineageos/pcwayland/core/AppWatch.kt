package org.lineageos.pcwayland.core

/**
 * Keeps the launcher's Linux apps in step with the containers. While pc-containerd's `watch_apps` runs (PROTOCOL.md;
 * [onWatching] to [onWatchEnded]) the apps are read once for every container, then only for the container each
 * `apps_changed` event names ([onChanged]) and for a container never read, and nothing polls. Without the watch (an
 * older daemon, or while it connects again) the app polls: every few seconds while a container runs (apps are
 * installed or removed only then) and not at all while none runs, until a container starts (a session saying hello
 * on the bridge, or a launch). There, a stopped container is read once more after it stops, then remembered. While
 * pc-containerd cannot be reached it is asked again every [unreachablePollMs].
 */
class AppWatch(private val runningPollMs: Long = 5_000, private val unreachablePollMs: Long = 30_000) {
    private class Snapshot(val apps: List<LinuxApp>, val wasRunning: Boolean)

    private val snapshots = mutableMapOf<String, Snapshot>()
    private var lastApps: List<LinuxApp>? = null
    private var locale: String? = null
    private var isWatching = false
    private var isAllChanged = false
    private val changed = mutableSetOf<String>()

    /** The containers to ask for `apps` now, in the order of [containers]. */
    fun containersToRead(containers: List<LinuxContainer>, locale: String): List<String> {
        if (this.locale != null && locale != this.locale) snapshots.clear()
        this.locale = locale
        val needsRead: (LinuxContainer) -> Boolean = if (isWatching) ::hasChanged else ::needsPolledRead
        return containers.filter(needsRead).map { it.name }.also {
            isAllChanged = false
            changed.clear()
        }
    }

    /** The daemon's watch began: every container is read once, then only on its events; polling stops. */
    fun onWatching() {
        isWatching = true
        isAllChanged = true
    }

    /** An `apps_changed` event: [container]'s desktop files changed, or it started or stopped. */
    fun onChanged(container: String) {
        changed += container
    }

    /** The watch ended (the daemon went away, or has no watch): polling takes over until it is back. */
    fun onWatchEnded() {
        isWatching = false
    }

    /**
     * Takes the `apps` answers ([read], by container) and returns every app when the list changed since
     * the last call, else null. Null too while a container never read could not be read: publishing
     * then would take its apps off the launcher.
     */
    fun update(containers: List<LinuxContainer>, read: Map<String, List<LinuxApp>>): List<LinuxApp>? {
        snapshots.keys.retainAll(containers.map { it.name }.toSet())
        for (container in containers) {
            val apps = read[container.name] ?: continue
            snapshots[container.name] = Snapshot(apps, container.isRunning)
        }
        if (containers.any { it.name !in snapshots }) return null
        val apps = containers.flatMap { snapshots.getValue(it.name).apps }
        if (apps == lastApps) return null
        lastApps = apps
        return apps
    }

    /**
     * The delay before the next look, or null when no container runs: nothing can change then. [containers] is null
     * when pc-containerd could not be reached.
     */
    fun nextDelayMs(containers: List<LinuxContainer>?): Long? = when {
        isWatching -> null
        containers == null -> unreachablePollMs
        containers.any { it.isRunning } -> runningPollMs
        else -> null
    }

    private fun hasChanged(container: LinuxContainer): Boolean =
        isAllChanged || container.name in changed || container.name !in snapshots

    private fun needsPolledRead(container: LinuxContainer): Boolean {
        val snapshot = snapshots[container.name] ?: return true
        return container.isRunning || snapshot.wasRunning
    }
}
