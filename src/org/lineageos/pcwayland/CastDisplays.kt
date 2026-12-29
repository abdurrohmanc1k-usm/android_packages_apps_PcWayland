package org.lineageos.pcwayland

import android.content.Context
import android.graphics.Point
import android.hardware.display.DisplayManager
import android.view.Display
import org.lineageos.pcwayland.core.Portal

/** The displays a screen cast can show: what the sharing question lists, and how a remembered share finds its display. */
object CastDisplays {
    /** A display to pick: its id now, its [key] for as long as it is the same screen, and its words in the question. */
    class Choice(val id: Int, val key: String, val label: String)

    /** The screens in use, the default one first; our own mirrors are not screens. */
    fun list(context: Context): List<Choice> =
        context.getSystemService(DisplayManager::class.java).displays
            .filter { it.state != Display.STATE_OFF && !ScreenCastSession.isMirror(it) }
            .sortedBy { if (it.displayId == Portal.CAST_DISPLAY) -1 else it.displayId }
            .map(::choiceOf)

    /** The display a remembered share was made on, when it is still there. */
    fun find(context: Context, key: String): Choice? = list(context).firstOrNull { it.key == key }

    fun byId(context: Context, id: Int): Choice? = list(context).firstOrNull { it.id == id }

    private fun choiceOf(display: Display): Choice {
        val size = Point()
        @Suppress("DEPRECATION")
        display.getRealSize(size)
        return Choice(display.displayId, display.uniqueId ?: display.name, "${display.name} (${size.x} x ${size.y})")
    }
}
