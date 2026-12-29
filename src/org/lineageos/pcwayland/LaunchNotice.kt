package org.lineageos.pcwayland

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.os.SystemClock
import org.lineageos.pcwayland.core.AppShortcut
import org.lineageos.pcwayland.core.LaunchExit
import org.lineageos.pcwayland.core.LaunchProgress

/**
 * "Opening <app>..." from the click on a Linux app until its first window maps (README, "Opening an app").
 * A short, silent notification with the app's icon; "Starting Linux..." while the container comes up. It
 * goes away when the window maps, when the launch fails, or on its own after [LaunchProgress.TIMEOUT_MS].
 * Launches in flight are remembered here: a second click on an app that is still opening starts nothing.
 * An app that ends with an error before its first window maps turns it into "<app> closed while opening", whose
 * Details show the end of its stderr ([LaunchErrorActivity]).
 */
object LaunchNotice {
    private const val CHANNEL = "launch"
    private const val ERROR_CHANNEL = "launch_errors"
    private const val TAG = "launch"
    private const val ERROR_TAG = "launch_error"
    private const val SHOWN_LINES = 3
    private const val DETAIL_LINES = 40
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

    /**
     * The app of [shortcut] ended with an error ([LaunchExit.isFailure]): when no window of it mapped yet, the notice
     * says it closed while opening. Once a window mapped, an error at its end is the app's own business.
     */
    fun onClosed(context: Context, shortcut: AppShortcut, exit: LaunchExit) {
        if (!progress.finish(shortcut.id)) return
        val notifications = context.getSystemService(NotificationManager::class.java)
        notifications.cancel(TAG, shortcut.id.hashCode())
        notifications.createNotificationChannel(
            NotificationChannel(ERROR_CHANNEL, context.getString(R.string.launch_error_channel), NotificationManager.IMPORTANCE_DEFAULT),
        )
        val title = context.getString(R.string.launch_closed, shortcut.label)
        val details = detailsOf(context, exit)
        val shown = exit.lastLines(SHOWN_LINES).joinToString("\n").ifEmpty { details }
        val open = PendingIntent.getActivity(
            context, shortcut.id.hashCode(), LaunchErrorActivity.intentFor(context, title, details),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        val notification = Notification.Builder(context, ERROR_CHANNEL)
            .setSmallIcon(android.R.drawable.stat_notify_error)
            .setLargeIcon(AppCatalog(context).iconFor(shortcut))
            .setContentTitle(title)
            .setContentText(shown)
            .setStyle(Notification.BigTextStyle().bigText(shown))
            .setContentIntent(open)
            .addAction(Notification.Action.Builder(null, context.getString(R.string.launch_details), open).build())
            .setAutoCancel(true)
            .build()
        notifications.notify(ERROR_TAG, shortcut.id.hashCode(), notification)
    }

    // The end of its stderr, or how it ended when it wrote nothing.
    private fun detailsOf(context: Context, exit: LaunchExit): String {
        val lines = exit.lastLines(DETAIL_LINES)
        if (lines.isNotEmpty()) return lines.joinToString("\n")
        if (exit.signal != 0) return context.getString(R.string.launch_closed_signal, exit.signal)
        return context.getString(R.string.launch_closed_status, exit.status)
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
