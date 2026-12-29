package org.lineageos.pcwayland.core

import kotlin.math.abs

/**
 * The bridge's "camera" service (BRIDGE.md): x11/pc-camera publishes Android's cameras as PipeWire camera nodes in a
 * container, and asks for one while a Linux app streams it. Android opens the camera, writes its frames as NV12 into
 * memfds and hands them over the camera socket.
 */
object CameraBridge {
    const val SERVICE = "camera"

    /** Camera streams a connection may run at once; sizes listed per camera. */
    const val MAX_STREAMS = 4
    const val MAX_SIZES = 16
    const val MAX_FPS = 120

    // The size apps get when they ask for none: 1280x720, then the nearest; above 1920x1080 last.
    private const val PREFERRED_AREA = 1280L * 720
    private const val LARGE_AREA = 1920L * 1080

    fun added(camera: CameraInfo) = BridgeMessage(
        "$SERVICE.added",
        mapOf(
            "camera" to camera.id,
            "name" to camera.name,
            "widths" to camera.sizes.map { it.width.toLong() },
            "heights" to camera.sizes.map { it.height.toLong() },
            "rates" to camera.sizes.map { it.maxFps.toLong() },
        ),
    )

    fun removed(id: String) = BridgeMessage("$SERVICE.removed", mapOf("camera" to id))

    /** The camera is open; the line carries the camera socket (BRIDGE.md, "The camera socket"). */
    fun started(request: CameraRequest.Start, fps: Int) = BridgeMessage(
        "$SERVICE.started",
        mapOf(
            "camera" to request.camera, "stream" to request.stream, "width" to request.width.toLong(),
            "height" to request.height.toLong(), "fps" to fps.toLong(),
        ),
    )

    /** Refused, unknown, busy or failed: pc-camera asks again only when its consumer starts again. */
    fun failed(request: CameraRequest.Start) =
        BridgeMessage("$SERVICE.failed", mapOf("camera" to request.camera, "stream" to request.stream))

    /** The order pc-camera offers the sizes in (the first is what a consumer that names none takes). */
    fun orderSizes(sizes: List<CameraSize>): List<CameraSize> =
        sizes.distinctBy { it.width to it.height }
            .sortedWith(compareBy<CameraSize>({ it.area > LARGE_AREA }, { abs(it.area - PREFERRED_AREA) }, { -it.maxFps }))
            .take(MAX_SIZES)

    /**
     * The camera's frame rate range for [fps] (CONTROL_AE_TARGET_FPS_RANGE): one that ends at it, the steadiest (the
     * highest lower end) first; else the lowest that reaches it; else the fastest. Null without ranges.
     */
    fun pickFpsRange(ranges: List<Pair<Int, Int>>, fps: Int): Pair<Int, Int>? =
        ranges.filter { it.second == fps }.maxByOrNull { it.first }
            ?: ranges.filter { it.second > fps }.minWithOrNull(compareBy<Pair<Int, Int>>({ it.second }, { -it.first }))
            ?: ranges.maxWithOrNull(compareBy<Pair<Int, Int>>({ it.second }, { it.first }))

    /** The fastest rate of a size from its minimum frame duration, within what the camera's ranges reach. */
    fun maxFpsOf(minFrameDurationNs: Long, rangesTop: Int): Int {
        val top = rangesTop.coerceIn(1, MAX_FPS)
        if (minFrameDurationNs <= 0) return top
        return (1_000_000_000L / minFrameDurationNs).toInt().coerceIn(1, top)
    }
}

/** NV12 as the camera socket carries it: the Y plane, then the CbCr plane, both with an even stride. */
object Nv12Layout {
    fun strideOf(width: Int) = (width + 1) and 1.inv()

    fun chromaOffsetOf(width: Int, height: Int) = strideOf(width) * height

    fun bytesOf(width: Int, height: Int) = strideOf(width) * (height + (height + 1) / 2)
}

data class CameraSize(val width: Int, val height: Int, val maxFps: Int) {
    val area get() = width.toLong() * height
}

/** One of Android's cameras as the containers see it: its id, a name for the apps, its sizes (preferred first). */
data class CameraInfo(val id: String, val name: String, val sizes: List<CameraSize>)

/** What a container's pc-camera asked for; [stream] is pc-camera's, unique on its connection. */
sealed interface CameraRequest {
    val stream: Long

    /** Open [camera] at that size and rate while a Linux app streams it. */
    data class Start(override val stream: Long, val camera: String, val width: Int, val height: Int, val fps: Int) : CameraRequest

    /** The stream [stream] is over: the camera closes. */
    data class Stop(override val stream: Long) : CameraRequest

    companion object {
        private const val MAX_ID_CHARS = 64
        private const val MAX_SIDE = 8192

        private val READERS: Map<String, (BridgeMessage, Long) -> CameraRequest?> = mapOf(
            "start" to { m, stream ->
                val camera = m.string("camera")?.takeIf { it.isNotEmpty() && it.length <= MAX_ID_CHARS }
                val width = m.long("width")?.takeIf { it in 1..MAX_SIDE }?.toInt()
                val height = m.long("height")?.takeIf { it in 1..MAX_SIDE }?.toInt()
                val fps = (m.long("fps") ?: 0L).coerceIn(1L, CameraBridge.MAX_FPS.toLong()).toInt()
                if (camera == null || width == null || height == null) null else Start(stream, camera, width, height, fps)
            },
            "stop" to { _, stream -> Stop(stream) },
        )

        /** Null for an unknown verb, a line without a stream, or a start without a camera and a size. */
        fun of(message: BridgeMessage): CameraRequest? {
            val stream = message.long("stream")?.takeIf { it > 0 } ?: return null
            return READERS[message.verb]?.invoke(message, stream)
        }
    }
}
