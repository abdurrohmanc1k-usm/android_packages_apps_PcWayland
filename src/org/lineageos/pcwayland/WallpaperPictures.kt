package org.lineageos.pcwayland

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.DisplayMetrics
import java.io.File

/** Pictures of the Wallpaper portal, decoded no larger than they need to be (a few times the display). */
object WallpaperPictures {
    private const val DISPLAYS_WIDE = 2

    /** The picture in [file] at a size that covers [metrics] at most [DISPLAYS_WIDE] times over; null when it is not an image. */
    fun decode(file: File, metrics: DisplayMetrics, targetPixels: Int = 0): Bitmap? {
        val wanted = targetPixels.takeIf { it > 0 } ?: (maxOf(metrics.widthPixels, metrics.heightPixels) * DISPLAYS_WIDE)
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }.also { BitmapFactory.decodeFile(file.path, it) }
        var sample = 1
        while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) >= wanted) sample *= 2
        return BitmapFactory.decodeFile(file.path, BitmapFactory.Options().apply { inSampleSize = sample })
    }
}
