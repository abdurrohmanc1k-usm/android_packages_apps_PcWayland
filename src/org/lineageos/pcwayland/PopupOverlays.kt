package org.lineageos.pcwayland

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.PixelFormat
import android.graphics.Rect
import android.graphics.Region
import android.hardware.display.DisplayManager
import android.os.SystemProperties
import android.util.Log
import android.view.Gravity
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowManager
import android.widget.FrameLayout

/**
 * Linux popups (menus, combo box lists, tooltips) past the edges of their window, as on a Linux desktop (README,
 * "Popups outside the window"). Each display gets one overlay window, made the first time a Linux window there asks:
 * an application overlay (above the apps, below the input method and the bars) that the system uid may add without
 * the person's permission, marked as a trusted overlay so the apps under it keep their touches. The compositor
 * parents a window's popup layers to the overlay's SurfaceView layer, at the window's place plus their own.
 *
 * Without an overlay (it could not be added, or `debug.pcwayland.popups_inside` is true) popups stay inside their
 * window, as before.
 */
class PopupOverlays(private val context: Context, private val hub: WindowHub) : NativeCompositor.PopupListener {
    private val overlays = mutableMapOf<Int, PopupOverlay>()
    // Displays where adding the overlay failed: not tried again.
    private val failed = mutableSetOf<Int>()

    /** The overlay of [displayId], added on first use; null when there is none (popups stay inside the window). */
    fun overlayOn(displayId: Int): PopupOverlay? {
        overlays[displayId]?.let { return it }
        if (displayId in failed || SystemProperties.getBoolean(PROP_INSIDE, false)) return null
        val overlay = add(displayId)
        if (overlay == null) failed += displayId else overlays[displayId] = overlay
        return overlay
    }

    /** The overlay left its display (the display went away): the next window there adds a new one. */
    fun forget(displayId: Int, overlay: PopupOverlay) {
        if (overlays[displayId] === overlay) overlays.remove(displayId)
    }

    // A window has one display: its popups leave every other overlay. The window's place is checked again, so popups
    // that open right after a move land where the window is now.
    override fun onPopupArea(window: Int, displayId: Int, rects: IntArray, hasGrab: Boolean) {
        val area = (0 until rects.size / 4).map { i ->
            Rect(rects[4 * i], rects[4 * i + 1], rects[4 * i] + rects[4 * i + 2], rects[4 * i + 1] + rects[4 * i + 3])
        }
        overlays.filterKeys { it != displayId }.values.forEach { it.setArea(window, emptyList(), false) }
        overlays[displayId]?.setArea(window, area, hasGrab)
        if (area.isNotEmpty()) hub.recordOf(window)?.activity?.view?.sendPopupPlace()
    }

    private fun add(displayId: Int): PopupOverlay? {
        val display = context.getSystemService(DisplayManager::class.java).getDisplay(displayId) ?: return null
        return runCatching {
            val windowContext = context.createDisplayContext(display)
                .createWindowContext(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY, null)
            val overlay = PopupOverlay(windowContext, displayId, this, hub)
            windowContext.getSystemService(WindowManager::class.java).addView(overlay, layoutParams())
            overlay
        }.onFailure { Log.w(TAG, "no popup overlay on display $displayId, popups stay inside their windows", it) }
            .getOrNull()
    }

    // The whole display, under nothing of the system's (cutout and bars included), never focused: the Linux window
    // keeps the keyboard while its menu is open.
    private fun layoutParams() = WindowManager.LayoutParams(
        WindowManager.LayoutParams.MATCH_PARENT,
        WindowManager.LayoutParams.MATCH_PARENT,
        WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
        WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL or
            WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
        PixelFormat.TRANSLUCENT,
    ).apply {
        title = "PcWayland popups"
        gravity = Gravity.TOP or Gravity.START
        layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
        fitInsetsTypes = 0
        setTrustedOverlay()
    }

    companion object {
        private const val TAG = "PcWayland"
        private const val PROP_INSIDE = "debug.pcwayland.popups_inside"
    }
}

/**
 * One display's popup overlay. Its SurfaceView layer holds the popups the compositor lifts out of their windows. It
 * takes input only where those popups are, or over the whole display while one holds a grab (a click anywhere else
 * then dismisses it, as xdg_popup.grab asks), and hands each event to the popup's window, moved into that window's
 * coordinates: WaylandView sends it on as if it had happened there.
 */
@SuppressLint("ViewConstructor")
class PopupOverlay(
    context: Context,
    private val displayId: Int,
    private val owner: PopupOverlays,
    private val hub: WindowHub,
) : FrameLayout(context), SurfaceHolder.Callback {
    private class Area(val rects: List<Rect>, val hasGrab: Boolean)

    private val areas = mutableMapOf<Int, Area>()
    private val surface = SurfaceView(context)
    // The window the touch gesture in progress went to (from its down to its up), 0 when none.
    private var gestureWindow = 0
    // The window the last hover went to: its hover exit goes there too, even off the popup.
    private var hoverWindow = 0

    init {
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
        surface.setCompositionOrder(1)
        surface.holder.addCallback(this)
        addView(surface)
    }

    /** Where the overlay's layer starts on the display (pixels): windows are placed relative to it. */
    fun locationOnScreen(): IntArray = IntArray(2).also { surface.getLocationOnScreen(it) }

    /** [window]'s popups are at [rects] (this view's pixels), one of them grabbing when [hasGrab]; none when empty. */
    fun setArea(window: Int, rects: List<Rect>, hasGrab: Boolean) {
        if (rects.isEmpty()) areas.remove(window) else areas[window] = Area(rects, hasGrab)
        updateTouchable()
    }

    override fun surfaceCreated(holder: SurfaceHolder) = NativeCompositor.nativeAttachOverlay(displayId, surface.surfaceControl)

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}

    override fun surfaceDestroyed(holder: SurfaceHolder) = NativeCompositor.nativeDetachOverlay(displayId)

    // Set before the first layout pass sends the window's input area: the overlay never takes the whole display
    // by mistake.
    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        updateTouchable()
    }

    override fun onDetachedFromWindow() {
        owner.forget(displayId, this)
        super.onDetachedFromWindow()
    }

    override fun dispatchTouchEvent(event: MotionEvent): Boolean =
        forward(event, touchTargetOf(event)) { view, moved -> view.onTouchEvent(moved) }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
        forward(event, pointerTargetOf(event)) { view, moved -> view.onGenericMotionEvent(moved) }

    // The pointer over a popup looks the way its client asked.
    override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon? =
        viewOf(targetAt(event))?.pointerIcon ?: super.onResolvePointerIcon(event, pointerIndex)

    // A grab takes the whole overlay (null: the window's own bounds), else only the popups.
    private fun updateTouchable() {
        val root = rootSurfaceControl ?: return
        if (areas.values.any { it.hasGrab }) return root.setTouchableRegion(null)
        val region = Region()
        areas.values.forEach { area -> area.rects.forEach { region.op(it, Region.Op.UNION) } }
        root.setTouchableRegion(region)
    }

    // A gesture stays with the window its down went to, even once the popup under it is gone.
    private fun touchTargetOf(event: MotionEvent): Int {
        if (event.actionMasked == MotionEvent.ACTION_DOWN) gestureWindow = windowAt(event.x, event.y)
        val window = gestureWindow
        if (event.actionMasked in GESTURE_ENDS) gestureWindow = 0
        return window
    }

    private fun pointerTargetOf(event: MotionEvent): Int {
        if (gestureWindow != 0) return gestureWindow
        if (event.actionMasked == MotionEvent.ACTION_HOVER_EXIT) return hoverWindow.also { hoverWindow = 0 }
        return windowAt(event.x, event.y).also { hoverWindow = it }
    }

    private fun targetAt(event: MotionEvent): Int = gestureWindow.takeIf { it != 0 } ?: windowAt(event.x, event.y)

    // The window whose popup is under the point; else the one holding a grab (the click outside dismisses it).
    private fun windowAt(x: Float, y: Float): Int {
        val px = x.toInt()
        val py = y.toInt()
        return areas.entries.firstOrNull { (_, area) -> area.rects.any { it.contains(px, py) } }?.key
            ?: areas.entries.firstOrNull { it.value.hasGrab }?.key
            ?: 0
    }

    private fun viewOf(window: Int): WaylandView? = hub.recordOf(window)?.activity?.view

    private fun forward(event: MotionEvent, window: Int, handle: (WaylandView, MotionEvent) -> Boolean): Boolean {
        val view = viewOf(window) ?: return false
        val own = locationOnScreen()
        val theirs = IntArray(2).also { view.getLocationOnScreen(it) }
        val moved = MotionEvent.obtain(event)
        moved.offsetLocation((own[0] - theirs[0]).toFloat(), (own[1] - theirs[1]).toFloat())
        handle(view, moved)
        moved.recycle()
        return true
    }

    companion object {
        private val GESTURE_ENDS = setOf(MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL)
    }
}
