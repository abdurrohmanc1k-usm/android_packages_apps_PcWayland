package org.lineageos.pcwayland.core

import kotlin.math.max

/**
 * Where a window dropped at a display edge lands, as the shell does for windows with Android's caption
 * (a client-side title bar moves its task with moveTaskTo, which skips that snapping).
 *
 * The regions follow DesktopModeVisualIndicator (WM Shell): a strip of desktop_mode_transition_region_thickness
 * (44dp) along the left and right edges, and along the top the centered desktop_mode_fullscreen_region_scale
 * (0.2) of the width, as tall as the status bar. The sides win in a corner, as there.
 */
object WindowSnap {
    const val EDGE_DP = 44
    const val TOP_CENTER_SCALE = 0.2f

    sealed interface Target {
        /** The window fills the work area, through the client's own maximize path. */
        data object Maximize : Target

        /** The window takes [bounds], one half of the work area. */
        data class Half(val bounds: Bounds) : Target
    }

    /**
     * The target for a drag of kind [edges] released at ([x], [y]) on [display], or null to leave the window
     * where it was dropped. [edgePx] is the side strip width in pixels. Only a move (no edges) snaps.
     */
    fun targetFor(edges: Int, x: Float, y: Float, display: Bounds, work: Bounds, edgePx: Int): Target? {
        if (edges != 0) return null
        val middle = (work.left + work.right) / 2
        return when {
            x < display.left + edgePx -> Target.Half(Bounds(work.left, work.top, middle, work.bottom))
            x >= display.right - edgePx -> Target.Half(Bounds(middle, work.top, work.right, work.bottom))
            isTopCenter(x, y, display, work) -> Target.Maximize
            else -> null
        }
    }

    private fun isTopCenter(x: Float, y: Float, display: Bounds, work: Bounds): Boolean {
        val half = (display.right - display.left) * TOP_CENTER_SCALE / 2f
        val center = (display.left + display.right) / 2f
        val barHeight = max(1, work.top - display.top)
        return x >= center - half && x < center + half && y < display.top + barHeight
    }
}
