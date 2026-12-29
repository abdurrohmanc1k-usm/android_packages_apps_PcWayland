package org.lineageos.pcwayland

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.os.SystemClock
import org.lineageos.pcwayland.core.InstallTarget
import org.lineageos.pcwayland.core.LinuxInstall
import org.lineageos.pcwayland.core.LinuxPackages
import org.lineageos.pcwayland.core.PackageKind

/**
 * Installs a package file from Android in a container (README, "Installing packages"): reads the package the
 * file holds, installs it with the package manager that fits the container's distro, shows the progress in a
 * notification and refreshes the launcher. Same pty path as [Uninstaller]. Blocking: off the main thread.
 */
object Installer {
    private const val CHANNEL = "install"
    private const val UPDATE_MS = 500L

    /** What the file at [path] (in [container]) installs, or null when the container's distro cannot install it. */
    fun inspect(container: String, kind: PackageKind, fileName: String, path: String): InstallTarget? {
        val argv = LinuxInstall.inspectArgv(kind, path) ?: return LinuxInstall.appImageTargetOf(fileName)
        return LinuxInstall.parseInspect(Uninstaller.runInContainer(container, argv, null, emptyMap()) { } ?: return null)
    }

    /** Installs [target] from [path] on a thread of its own, with a notification that follows it. */
    fun start(context: Context, container: String, target: InstallTarget, path: String, fileName: String) {
        val app = context.applicationContext
        Thread { install(app, container, target, path, fileName) }.start()
    }

    private fun install(context: Context, container: String, target: InstallTarget, path: String, fileName: String) {
        val notifications = context.getSystemService(NotificationManager::class.java)
        notifications.createNotificationChannel(
            NotificationChannel(CHANNEL, context.getString(R.string.install_channel), NotificationManager.IMPORTANCE_LOW),
        )
        val id = (container + path).hashCode()
        val title = context.getString(R.string.install_running, target.name)
        notifications.notify(id, progressOf(context, title, ""))
        val command = LinuxInstall.installCommand(target.manager, path, fileName)
        var lastUpdate = 0L
        // The network first: the container may be stopped, and the package manager downloads what the package needs.
        DaemonConnection.withClient { it.start(container, findDnsServers(context), findVpnNetwork(context)) }
        val output = command?.let {
            Uninstaller.runInContainer(container, LinuxInstall.withExitStatus(it.argv), it.user, LinuxInstall.INSTALL_ENVIRONMENT) { text ->
                val now = SystemClock.elapsedRealtime()
                if (now - lastUpdate < UPDATE_MS) return@runInContainer
                lastUpdate = now
                notifications.notify(id, progressOf(context, title, LinuxPackages.lastLineOf(text)))
            }
        }
        val isInstalled = output?.let(LinuxInstall::exitStatusOf) == 0
        val done = if (isInstalled) R.string.install_done else R.string.install_failed
        notifications.notify(id, resultOf(context, context.getString(done, target.name)))
        if (isInstalled) ShortcutSync(context).run()
    }

    private fun progressOf(context: Context, title: String, text: String): Notification =
        Notification.Builder(context, CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_download)
            .setContentTitle(title)
            .setContentText(text)
            .setProgress(0, 0, true)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .build()

    private fun resultOf(context: Context, title: String): Notification =
        Notification.Builder(context, CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_download_done)
            .setContentTitle(title)
            .setAutoCancel(true)
            .build()
}
