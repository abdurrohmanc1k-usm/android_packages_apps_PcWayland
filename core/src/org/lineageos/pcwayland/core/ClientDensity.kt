package org.lineageos.pcwayland.core

/**
 * Android pixels per logical unit of a Wayland client, from the Android density of its display. Never
 * below 1: under 160 dpi (Scale 80% or 90%, a smaller Display size) a client drawing at scale 1 would be
 * shrunk by SurfaceFlinger and come out blurry, and most toolkits cannot draw below scale 1 (Chromium
 * clamps it). At 1 every buffer pixel is a screen pixel, so Linux windows stay sharp at the size they
 * have at 100%. Everything that turns logical units into pixels uses this, the compositor included.
 */
object ClientDensity {
    fun of(androidDensity: Float): Float = maxOf(androidDensity, 1f)
}
