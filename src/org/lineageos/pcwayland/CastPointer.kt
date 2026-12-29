package org.lineageos.pcwayland

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.hardware.display.DisplayManager
import android.util.Log
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import java.nio.ByteBuffer
import kotlin.math.roundToInt

/** The picture of the pointer a metadata cast sends: a square of [size] pixels, RGBA bytes, the tip at [hotspot]. */
class CastArrow(val size: Int, val hotspot: Int, val pixels: ByteArray)

/**
 * The pointer of a screen cast that is not in its picture (cursor modes hidden and metadata). Android draws the mouse
 * pointer as a layer of the display, so the mirror carries it unless a window that is "sensitive for privacy" is on
 * that display (InputManager then marks the pointer's layer to stay out of mirrors and screenshots). This is that
 * window: one pixel, nearly transparent, a trusted overlay. For metadata it covers the display as an input spy, which
 * sees the mouse go by without taking any event, and tells [onMoved] where the pointer is.
 * Runs on the cast's thread; [open] is false when Android refuses the window (the pointer then stays in the picture).
 */
class CastPointer(
    private val context: Context,
    private val displayId: Int,
    private val serial: Int,
    private val isTracking: Boolean,
    private val onMoved: (x: Int, y: Int, isVisible: Boolean) -> Unit,
) {
    private var windows: WindowManager? = null
    private var view: View? = null

    fun open(): Boolean {
        val display = context.getSystemService(DisplayManager::class.java).getDisplay(displayId) ?: return false
        return runCatching {
            val windowContext = context.createDisplayContext(display)
                .createWindowContext(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY, null)
            val shown = View(windowContext).apply {
                setBackgroundColor(NEARLY_TRANSPARENT)
                if (isTracking) {
                    setOnHoverListener { _, event -> onMouse(event) }
                    setOnTouchListener { _, event -> onMouse(event) }
                }
            }
            val manager = windowContext.getSystemService(WindowManager::class.java)
            manager.addView(shown, paramsOf())
            windows = manager
            view = shown
        }.onFailure { Log.w(TAG, "screen cast pointer: ${it.message}") }.isSuccess
    }

    fun close() {
        val shown = view ?: return
        runCatching { windows?.removeViewImmediate(shown) }
        view = null
    }

    private fun paramsOf(): WindowManager.LayoutParams {
        val side = if (isTracking) WindowManager.LayoutParams.MATCH_PARENT else 1
        val flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
            WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS or WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL
        return WindowManager.LayoutParams(side, side, WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY, flags, PixelFormat.TRANSLUCENT)
            .apply {
                gravity = Gravity.TOP or Gravity.START
                title = "$TITLE$serial"
                privateFlags = privateFlags or WindowManager.LayoutParams.PRIVATE_FLAG_TRUSTED_OVERLAY
                inputFeatures = inputFeatures or WindowManager.LayoutParams.INPUT_FEATURE_SENSITIVE_FOR_PRIVACY or
                    (if (isTracking) WindowManager.LayoutParams.INPUT_FEATURE_SPY else 0)
            }
    }

    // Only a mouse is the pointer; fingers and pens have none. The event is never consumed.
    private fun onMouse(event: MotionEvent): Boolean {
        if (event.getToolType(0) != MotionEvent.TOOL_TYPE_MOUSE) return false
        onMoved(event.rawX.roundToInt(), event.rawY.roundToInt(), event.actionMasked != MotionEvent.ACTION_HOVER_EXIT)
        return false
    }

    companion object {
        private const val TAG = "PcWayland"
        private const val TITLE = "pc-screencast-pointer-"
        private const val NEARLY_TRANSPARENT = 0x01000000

        /** An arrow of [densityDpi]'s size, black with a white edge, its tip at the hotspot; RGBA bytes. */
        fun drawArrow(densityDpi: Int): CastArrow {
            val side = (ARROW_DP * densityDpi / DEFAULT_DPI).coerceIn(MIN_SIDE, MAX_SIDE)
            val bitmap = Bitmap.createBitmap(side, side, Bitmap.Config.ARGB_8888)
            val unit = side / ARROW_UNITS
            val path = Path().apply {
                moveTo(HOTSPOT_UNITS * unit, HOTSPOT_UNITS * unit)
                lineTo(HOTSPOT_UNITS * unit, 17f * unit)
                lineTo(5f * unit, 13.5f * unit)
                lineTo(8f * unit, 20f * unit)
                lineTo(10.5f * unit, 19f * unit)
                lineTo(7.5f * unit, 12.5f * unit)
                lineTo(12.5f * unit, 12.5f * unit)
                close()
            }
            val canvas = Canvas(bitmap)
            canvas.drawPath(path, Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE; style = Paint.Style.STROKE; strokeWidth = 2f * unit })
            canvas.drawPath(path, Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.BLACK })
            val buffer = ByteBuffer.allocate(bitmap.byteCount)
            bitmap.copyPixelsToBuffer(buffer)
            bitmap.recycle()
            return CastArrow(side, (HOTSPOT_UNITS * unit).roundToInt(), buffer.array())
        }

        private const val ARROW_DP = 24
        private const val DEFAULT_DPI = 160
        private const val MIN_SIDE = 16
        private const val MAX_SIDE = 64 // what pc-screencast takes
        private const val ARROW_UNITS = 24f
        private const val HOTSPOT_UNITS = 2f
    }
}
