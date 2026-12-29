package org.lineageos.pcwayland

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import android.util.Log

/**
 * In the foreground (type camera) while Linux apps have a camera open ([LinuxCamera] starts and stops it): Android keeps
 * the camera for a call whose Linux window is behind another app, and the notification names the containers and stops
 * every stream. Android's camera indicator shows by itself.
 */
class LinuxCameraService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val camera = (application as WaylandApp).camera
        val isStop = intent?.action == ACTION_STOP
        if (isStop) camera.stopAll()
        val containers = camera.containersInUse().takeUnless { isStop }.orEmpty()
        // A start through startForegroundService must reach startForeground, even with nothing left to show.
        runCatching { startForeground(NOTIFICATION_ID, buildNotification(containers), ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA) }
            .onFailure { Log.w(TAG, "camera: ${it.message}") }
        if (containers.isNotEmpty()) return START_NOT_STICKY
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
        return START_NOT_STICKY
    }

    private fun buildNotification(containers: List<String>): Notification {
        getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel(CHANNEL, getString(R.string.camera_channel), NotificationManager.IMPORTANCE_LOW),
        )
        val stopIntent = Intent(this, LinuxCameraService::class.java).setAction(ACTION_STOP)
        val stop = PendingIntent.getService(this, 0, stopIntent, PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(getString(R.string.camera_in_use))
            .setContentText(containers.joinToString(", "))
            .setOngoing(true)
            .setCategory(Notification.CATEGORY_STATUS)
            .addAction(Notification.Action.Builder(null, getString(R.string.camera_stop), stop).build())
            .build()
    }

    private companion object {
        const val TAG = "PcWayland"
        const val CHANNEL = "camera_active"
        const val NOTIFICATION_ID = 2 // CompositorService's foreground notification is 1
        const val ACTION_STOP = "org.lineageos.pcwayland.action.STOP_CAMERA"
    }
}
