package org.lineageos.pcwayland

import android.content.Context
import android.graphics.ImageFormat
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.media.Image
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.os.ParcelFileDescriptor
import android.system.Os
import android.system.OsConstants
import android.util.Log
import android.util.Range
import android.view.Surface
import org.lineageos.pcwayland.core.CameraBridge
import org.lineageos.pcwayland.core.Nv12Layout
import java.nio.ByteBuffer
import java.util.concurrent.Executor

/**
 * One camera stream of a container (BRIDGE.md, "The camera socket"): Camera2 opens the camera into an ImageReader in
 * YUV_420_888 at the size and rate pc-camera asked for, and each image is copied as NV12 into one of a few memfds,
 * which go to the container once and are named by their slot with every frame. pc-camera gives each slot back once
 * it copied the frame; a frame that finds every slot with pc-camera is dropped. The camera closes when either side
 * ends the socket, on [stop], or when the camera goes (unplugged, taken by another app, an error). Everything but
 * [start] and [stop] runs on the session's own thread.
 */
class CameraSession(
    private val context: Context,
    val container: String,
    val cameraId: String,
    private val width: Int,
    private val height: Int,
    private val fps: Int,
    private val onEnded: (CameraSession) -> Unit,
) {
    private class Slot(val memory: ParcelFileDescriptor, val address: Long, var isSent: Boolean = false)

    private val thread = HandlerThread("camera-$cameraId").apply { start() }
    private val handler = Handler(thread.looper)
    private val executor = Executor { handler.post(it) }
    private val cameras = context.getSystemService(CameraManager::class.java)
    private val frameBytes = Nv12Layout.bytesOf(width, height)
    private var socket: ParcelFileDescriptor? = null
    private var reader: ImageReader? = null
    private var device: CameraDevice? = null
    private var capture: CameraCaptureSession? = null
    private val slots = ArrayList<Slot>()
    private val free = ArrayDeque<Int>()
    private var sequence = 0L
    private var isEnded = false

    private val deviceCallback = object : CameraDevice.StateCallback() {
        override fun onOpened(camera: CameraDevice) {
            if (isEnded) return camera.close()
            device = camera
            configure(camera)
        }

        override fun onDisconnected(camera: CameraDevice) {
            camera.close()
            end()
        }

        override fun onError(camera: CameraDevice, error: Int) {
            Log.w(TAG, "camera $cameraId: error $error")
            camera.close()
            end()
        }
    }

    private val captureCallback = object : CameraCaptureSession.StateCallback() {
        override fun onConfigured(session: CameraCaptureSession) {
            if (isEnded) return session.close()
            capture = session
            val surface = reader?.surface ?: return end()
            runCatching { session.setRepeatingRequest(buildRequest(session.device, surface), null, handler) }
                .onFailure {
                    Log.w(TAG, "camera $cameraId: ${it.message}")
                    end()
                }
        }

        override fun onConfigureFailed(session: CameraCaptureSession) {
            Log.w(TAG, "camera $cameraId: the capture session was refused")
            end()
        }
    }

    /** Any thread: the container's end of the camera socket, or null; the camera opens on the session's thread. */
    fun start(): ParcelFileDescriptor? {
        val pair = runCatching { ParcelFileDescriptor.createSocketPair(OsConstants.SOCK_SEQPACKET) }.getOrNull()
        val releases = pair?.let { runCatching { it[0].dup() }.getOrNull() }
        if (pair == null || releases == null) {
            pair?.forEach(::closeQuietly)
            thread.quitSafely()
            return null
        }
        socket = pair[0]
        handler.post(::open)
        Thread({ readReleases(releases) }, "camera-$cameraId-releases").start()
        return pair[1]
    }

    /** Any thread, any number of times: the camera, the socket (so pc-camera's stream ends) and the memfds go. */
    fun stop() {
        handler.post(::end)
    }

    private fun open() {
        if (isEnded) return
        val created = runCatching {
            ImageReader.newInstance(width, height, ImageFormat.YUV_420_888, MAX_IMAGES).apply {
                setOnImageAvailableListener({ onImageAvailable(it) }, handler)
            }
        }.onFailure { Log.w(TAG, "camera $cameraId: ${it.message}") }.getOrNull() ?: return end()
        reader = created
        runCatching { cameras.openCamera(cameraId, executor, deviceCallback) }
            .onFailure {
                Log.w(TAG, "camera $cameraId: ${it.message}")
                end()
            }
    }

    private fun configure(camera: CameraDevice) {
        val surface = reader?.surface ?: return end()
        val configuration = SessionConfiguration(
            SessionConfiguration.SESSION_REGULAR, listOf(OutputConfiguration(surface)), executor, captureCallback,
        )
        runCatching { camera.createCaptureSession(configuration) }
            .onFailure {
                Log.w(TAG, "camera $cameraId: ${it.message}")
                end()
            }
    }

    // A video template where the camera has one (steady frame rate), else the preview's.
    private fun buildRequest(camera: CameraDevice, surface: Surface): CaptureRequest {
        val builder = runCatching { camera.createCaptureRequest(CameraDevice.TEMPLATE_RECORD) }
            .getOrElse { camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW) }
        builder.addTarget(surface)
        readFpsRange()?.let { builder.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, it) }
        return builder.build()
    }

    private fun readFpsRange(): Range<Int>? {
        val ranges = runCatching {
            cameras.getCameraCharacteristics(cameraId).get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)
        }.getOrNull()?.toList().orEmpty()
        val picked = CameraBridge.pickFpsRange(ranges.map { it.lower to it.upper }, fps) ?: return null
        return Range(picked.first, picked.second)
    }

    private fun onImageAvailable(source: ImageReader) {
        if (source !== reader || isEnded) return
        val image = runCatching { source.acquireLatestImage() }.getOrNull() ?: return
        try {
            send(image)
        } finally {
            image.close()
        }
    }

    private fun send(image: Image) {
        val fd = socket?.fd ?: return
        val index = takeSlot() ?: return
        val slot = slots[index]
        if (!copy(image, slot)) return free.addLast(index)
        if (!slot.isSent && !CameraNative.nativeSendBuffer(fd, index, slot.memory.fd, width, height)) {
            Log.w(TAG, "camera $cameraId: buffer $index not sent, the stream ends")
            return end()
        }
        slot.isSent = true
        if (!ScreenCastNative.nativeSendFrame(fd, index, sequence++, System.nanoTime())) end()
    }

    private fun copy(image: Image, slot: Slot): Boolean {
        val planes = image.planes
        if (planes.size < YUV_PLANES || image.width != width || image.height != height) return false
        val (y, u, v) = planes
        return CameraNative.nativeCopyNv12(
            slot.address, frameBytes, y.buffer, y.rowStride, u.buffer, v.buffer, u.rowStride, u.pixelStride, width, height,
        )
    }

    private fun takeSlot(): Int? = free.removeFirstOrNull() ?: createSlot()

    // A memfd of one NV12 frame, mapped here for good.
    private fun createSlot(): Int? {
        if (slots.size >= MAX_SLOTS) return null
        return runCatching {
            val created = Os.memfd_create(MEMFD_NAME, OsConstants.MFD_CLOEXEC)
            try {
                Os.ftruncate(created, frameBytes.toLong())
                val address = Os.mmap(0, frameBytes.toLong(), OsConstants.PROT_READ or OsConstants.PROT_WRITE, OsConstants.MAP_SHARED, created, 0)
                slots.add(Slot(ParcelFileDescriptor.dup(created), address))
                slots.size - 1
            } finally {
                Os.close(created)
            }
        }.onFailure { Log.w(TAG, "camera $cameraId: ${it.message}") }.getOrNull()
    }

    private fun release(slot: Int) {
        if (slot in slots.indices && slot !in free) free.addLast(slot)
    }

    // Its own fd: end() closes the session's, after shutting the socket down so that this read returns.
    private fun readReleases(fd: ParcelFileDescriptor) {
        try {
            for (slot in generateSequence { ScreenCastNative.nativeReadRelease(fd.fd).takeIf { it >= 0 } }) {
                handler.post { release(slot) }
            }
        } finally {
            closeQuietly(fd)
            handler.post(::end)
        }
    }

    private fun end() {
        if (isEnded) return
        isEnded = true
        runCatching { capture?.close() }
        runCatching { device?.close() }
        reader?.close()
        socket?.let {
            runCatching { Os.shutdown(it.fileDescriptor, OsConstants.SHUT_RDWR) }
            closeQuietly(it)
        }
        slots.forEach {
            runCatching { Os.munmap(it.address, frameBytes.toLong()) }
            closeQuietly(it.memory)
        }
        slots.clear()
        free.clear()
        thread.quitSafely()
        onEnded(this)
    }

    private fun closeQuietly(fd: ParcelFileDescriptor) {
        runCatching { fd.close() }
    }

    private companion object {
        const val TAG = "PcWayland"
        const val MEMFD_NAME = "pc-camera"
        const val MAX_IMAGES = 3
        const val MAX_SLOTS = 3
        const val YUV_PLANES = 3
    }
}

/** The JNI of a camera stream (native/android/camera.cc); frames and releases go through [ScreenCastNative]. */
object CameraNative {
    init {
        System.loadLibrary("pcwayland_jni")
    }

    /** Announces slot [slot]: the memfd [fd] (sent as SCM_RIGHTS) holds NV12 frames of that size. */
    @JvmStatic external fun nativeSendBuffer(socket: Int, slot: Int, fd: Int, width: Int, height: Int): Boolean

    /** Writes an image's YUV_420_888 planes as NV12 at [target], which holds [capacity] bytes. */
    @JvmStatic external fun nativeCopyNv12(
        target: Long,
        capacity: Int,
        y: ByteBuffer,
        yRowStride: Int,
        u: ByteBuffer,
        v: ByteBuffer,
        uvRowStride: Int,
        uvPixelStride: Int,
        width: Int,
        height: Int,
    ): Boolean
}
