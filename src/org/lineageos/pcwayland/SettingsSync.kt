package org.lineageos.pcwayland

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.database.ContentObserver
import android.os.Handler
import android.os.HandlerThread
import android.provider.Settings
import android.text.format.DateFormat
import org.lineageos.pcwayland.core.AndroidSettings
import org.lineageos.pcwayland.core.DaemonResult
import java.util.TimeZone

/**
 * Sends Android's settings to pc-containerd ([AndroidSettings], its `settings` request) at start and when one
 * changes: the configuration (language, dark mode, font size, and the accent, which a theme overlay changes), the
 * time zone broadcast, the pointer scale, the 12/24-hour clock and Remove animations (the animator duration scale).
 * The daemon applies them to the running containers and keeps them for the ones that start later. Runs on a thread
 * of its own; a send that cannot reach the daemon is tried again. Android's keyboard repeat goes to the compositor
 * as it changes (wl_keyboard.repeat_info), for the windows already open too.
 */
class SettingsSync(private val context: Context) {
    private val thread = HandlerThread("settings").apply { start() }
    private val handler = Handler(thread.looper)
    private var lastSent: AndroidSettings? = null

    private val timeZoneReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) = post()
    }

    private val settingsObserver = object : ContentObserver(handler) {
        override fun onChange(selfChange: Boolean) = send()
    }

    // On a binder thread (no handler): send() clears this thread's queue, which must not drop a key repeat change.
    private val keyRepeatObserver = object : ContentObserver(null) {
        override fun onChange(selfChange: Boolean) = CompositorService.applyKeyRepeat(context)
    }

    fun start() {
        context.registerReceiver(
            timeZoneReceiver, IntentFilter(Intent.ACTION_TIMEZONE_CHANGED), null, handler, Context.RECEIVER_NOT_EXPORTED,
        )
        val resolver = context.contentResolver
        listOf(
            Settings.System.getUriFor(POINTER_SCALE),
            Settings.System.getUriFor(Settings.System.TIME_12_24),
            Settings.Global.getUriFor(Settings.Global.ANIMATOR_DURATION_SCALE),
        ).forEach { resolver.registerContentObserver(it, false, settingsObserver) }
        CompositorService.KEY_REPEAT_SETTINGS.forEach {
            resolver.registerContentObserver(Settings.Secure.getUriFor(it), false, keyRepeatObserver)
        }
        post()
    }

    /** The language, dark mode, the font size or the accent may have changed. */
    fun onConfigurationChanged() = post()

    fun stop() {
        runCatching { context.unregisterReceiver(timeZoneReceiver) }
        context.contentResolver.unregisterContentObserver(settingsObserver)
        context.contentResolver.unregisterContentObserver(keyRepeatObserver)
        handler.removeCallbacksAndMessages(null)
        thread.quitSafely()
    }

    private fun post() {
        handler.post(::send)
    }

    private fun send() {
        val settings = read()
        if (settings == lastSent) return
        handler.removeCallbacksAndMessages(null)
        val result = DaemonConnection.withClient { it.settings(settings) }
        if (result is DaemonResult.Ok) {
            lastSent = settings
            return
        }
        handler.postDelayed(::send, RETRY_MS)
    }

    private fun read(): AndroidSettings {
        val config = context.resources.configuration
        val scale = Settings.System.getFloat(context.contentResolver, POINTER_SCALE, 1f)
        return AndroidSettings(
            AndroidSettings.localeOf(config.locales[0].toLanguageTag()),
            readTimeZone(),
            config.isNightModeActive,
            AndroidSettings.hexOf(context.getColor(android.R.color.system_accent1_500)),
            AndroidSettings.cursorSizeOf(scale),
            AndroidSettings.textScaleOf(config.fontScale),
            DateFormat.is24HourFormat(context),
            Settings.Global.getFloat(context.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) != 0f,
        )
    }

    // The process keeps the zone it started with until the framework resets it, which may come after the
    // broadcast reaches this receiver: read it again.
    private fun readTimeZone(): String {
        TimeZone.setDefault(null)
        return TimeZone.getDefault().id
    }

    companion object {
        private const val RETRY_MS = 10_000L

        /** Settings.System.POINTER_SCALE (hidden): a float, 1 by default. */
        private const val POINTER_SCALE = "pointer_scale"
    }
}
