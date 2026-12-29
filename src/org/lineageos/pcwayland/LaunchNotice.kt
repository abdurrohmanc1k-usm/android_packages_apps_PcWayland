package org.lineageos.pcwayland

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.os.SystemClock
import org.lineageos.pcwayland.core.AppShortcut
import org.lineageos.pcwayland.core.LaunchProgress

/**
 * "Opening <app>..." from the click on a Linux app until its first window maps (README, "Opening an app").
 * A short, silent notification with the app's icon; "Starting Linux..." while the container comes up. It
 * goes away when the window maps, when the launch fails, or on its own after [LaunchProgress.TIMEOUT_MS].
 * Launches in flight are remembered here: a second click on an app that is still opening starts nothing.
 */
object LaunchNotice {
    private const val CHANNEL = "launch"
    private const val TAG = "launch"
    private val progress = LaunchProgress()

    /** False when [shortcut] is already opening and may not run twice: the caller starts nothing. */
    fun begin(context: Context, shortcut: AppShortcut, isRepeatable: Boolean): Boolean {
        if (!progress.begin(shortcut.id, isRepeatable, SystemClock.elapsedRealtime())) return false
        showOpening(context, shortcut)
        return true
    }

    fun showOpening(context: Context, shortcut: AppShortcut) =
        show(context, shortcut, context.getString(R.string.launch_opening, shortcut.label))

    fun showStarting(context: Context, shortcut: AppShortcut) =
        show(context, shortcut, context.getString(R.string.launch_starting_linux))

    /** The launch of [shortcutId] ended without a window (the daemon refused it): nothing is opening any more. */
    fun cancel(context: Context, shortcutId: String) {
        progress.finish(shortcutId)
        context.getSystemService(NotificationManager::class.java).cancel(TAG, shortcutId.hashCode())
    }

    /** A window of the app [appId] mapped: its launch is done. */
    fun onWindowMapped(context: Context, appId: String) {
        val shortcutId = AppCatalog(context).linuxAppOf(appId) ?: return
        if (progress.finish(shortcutId)) {
            context.getSystemService(NotificationManager::class.java).cancel(TAG, shortcutId.hashCode())
        }
    }

    private fun show(context: Context, shortcut: AppShortcut, title: String) {
        val notifications = context.getSystemService(NotificationManager::class.java)
        notifications.createNotificationChannel(
            NotificationChannel(CHANNEL, context.getString(R.string.launch_channel), NotificationManager.IMPORTANCE_LOW),
        )
        val notification = Notification.Builder(context, CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_download)
            .setLargeIcon(AppCatalog(context).iconFor(shortcut))
            .setContentTitle(title)
            .setProgress(0, 0, true)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setTimeoutAfter(LaunchProgress.TIMEOUT_MS)
            .build()
        notifications.notify(TAG, shortcut.id.hashCode(), notification)
    }
}
