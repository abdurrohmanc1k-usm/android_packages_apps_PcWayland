package org.lineageos.pcwayland

import android.content.Context
import android.database.ContentObserver
import android.os.Handler
import android.provider.Settings

/** Sends the title bar setting ([KEY]) to the compositor, at start and when it changes. Open windows keep theirs. */
class TitleBarSync(private val context: Context, handler: Handler) {
    private val observer = object : ContentObserver(handler) {
        override fun onChange(selfChange: Boolean) = send()
    }

    fun start() {
        context.contentResolver.registerContentObserver(Settings.Secure.getUriFor(KEY), false, observer)
        send()
    }

    fun stop() = context.contentResolver.unregisterContentObserver(observer)

    private fun send() =
        NativeCompositor.nativeSetAlwaysServerSide(Settings.Secure.getInt(context.contentResolver, KEY, 0) != 0)

    companion object {
        /** Settings.Secure, 0 (default) or 1; the Settings app writes it: change both together. */
        const val KEY = "pc_linux_android_title_bar"
    }
}
