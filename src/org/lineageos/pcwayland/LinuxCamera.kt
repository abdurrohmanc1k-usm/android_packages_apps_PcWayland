package org.lineageos.pcwayland

import android.content.Intent
import android.graphics.ImageFormat
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CameraMetadata
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbManager
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import org.lineageos.pcwayland.core.BridgeMessage
import org.lineageos.pcwayland.core.CameraBridge
import org.lineageos.pcwayland.core.CameraInfo
import org.lineageos.pcwayland.core.CameraRequest
import org.lineageos.pcwayland.core.CameraSize
import java.io.FileDescriptor
import java.util.concurrent.ConcurrentHashMap
import kotlin.reflect.KClass

/**
 * The containers' cameras (the bridge's "camera" service, BRIDGE.md; x11/pc-camera in the containers): Android's
 * cameras listed to every pc-camera, which publishes each as a PipeWire camera node, and one [CameraSession] per
 * stream a Linux app runs, once the container may use the camera ([LinuxCameraAccess]). While a session runs,
 * [LinuxCameraService] stays in the foreground (type camera) with a Stop; Android's camera indicator shows by itself.
 * The list and the starts run on the service's own thread.
 */
class LinuxCamera(private val app: WaylandApp) : BridgeHandler {
    override val service = CameraBridge.SERVICE

    /** The containers' answers (the Camera portal asks through it too). */
    val access = LinuxCameraAccess(app)

    private val thread = HandlerThread("linux-camera").apply { start() }
    private val handler = Handler(thread.looper)
    private val cameras = app.getSystemService(CameraManager::class.java)
    private val peers = ConcurrentHashMap.newKeySet<BridgePeer>()
    private val sessions = ConcurrentHashMap<Pair<BridgePeer, Long>, CameraSession>()
    private val asked = ConcurrentHashMap.newKeySet<Pair<BridgePeer, Long>>() // starts waiting for the answer
    private var listed: Map<String, CameraInfo> = emptyMap() // the service's thread only
    private var isWatching = false

    /** A camera came, went, opened or closed: the list is read again and only its changes are sent. */
    private val availability = object : CameraManager.AvailabilityCallback() {
        override fun onCameraAvailable(cameraId: String) = refresh()

        override fun onCameraUnavailable(cameraId: String) = refresh()
    }

    private class Found(val id: String, val facing: Int, val sizes: List<CameraSize>)

    // In order on the service's thread: a stop that comes while its start waits for the answer cancels it.
    private val handlers: Map<KClass<out CameraRequest>, (BridgePeer, CameraRequest) -> Unit> = mapOf(
        CameraRequest.Start::class to { peer, request -> start(peer, request as CameraRequest.Start) },
        CameraRequest.Stop::class to { peer, request ->
            asked.remove(peer to request.stream)
            sessions.remove(peer to request.stream)?.stop()
        },
    )

    override fun onHello(peer: BridgePeer) {
        peers.add(peer)
        handler.post {
            watch()
            listed.values.forEach { peer.send(CameraBridge.added(it)) }
        }
    }

    override fun onDisconnected(peer: BridgePeer) {
        peers.remove(peer)
        asked.removeIf { it.first == peer }
        sessions.keys.filter { it.first == peer }.forEach { sessions.remove(it)?.stop() }
    }

    override fun onMessage(peer: BridgePeer, message: BridgeMessage, fds: List<FileDescriptor>) {
        val request = CameraRequest.of(message)
        val handle = request?.let { handlers[it::class] }
        if (request == null || handle == null) {
            Log.w(TAG, "camera: $peer: ${message.type} refused")
            return
        }
        handler.post { handle(peer, request) }
    }

    /** The Stop of the camera's notification: every stream ends, and pc-camera asks again only for a new one. */
    fun stopAll() {
        sessions.keys.toList().forEach { sessions.remove(it)?.stop() }
    }

    /** The person took the camera from [container] (LinuxAppInfoActivity). */
    fun stopContainer(container: String) {
        sessions.keys.filter { it.first.container == container }.forEach { sessions.remove(it)?.stop() }
    }

    /** The containers whose apps have the camera open now (LinuxCameraService's notification). */
    fun containersInUse(): List<String> = sessions.values.map { it.container }.distinct().sorted()

    private fun start(peer: BridgePeer, request: CameraRequest.Start) {
        val size = listed[request.camera]?.sizes?.firstOrNull { it.width == request.width && it.height == request.height }
        val count = sessions.keys.count { it.first == peer } + asked.count { it.first == peer }
        if (size == null || count >= CameraBridge.MAX_STREAMS) return peer.send(CameraBridge.failed(request))
        asked.add(peer to request.stream)
        access.ask(peer, NO_APP_ID) { isAllowed -> handler.post { onAnswer(peer, request, size, isAllowed) } }
    }

    // A start that was stopped meanwhile, or whose peer went away, opens nothing.
    private fun onAnswer(peer: BridgePeer, request: CameraRequest.Start, size: CameraSize, isAllowed: Boolean) {
        if (!asked.remove(peer to request.stream) || peer !in peers) return
        if (!isAllowed) return peer.send(CameraBridge.failed(request))
        open(peer, request, size)
    }

    // One stream per camera and connection: a newer start of the same camera replaces the older one.
    private fun open(peer: BridgePeer, request: CameraRequest.Start, size: CameraSize) {
        sessions.filter { it.key.first == peer && it.value.cameraId == request.camera }.keys.forEach { sessions.remove(it)?.stop() }
        val key = peer to request.stream
        val fps = request.fps.coerceAtMost(size.maxFps)
        val session = CameraSession(app, peer.container, request.camera, request.width, request.height, fps) { ended ->
            sessions.remove(key, ended)
            updateForeground()
        }
        val socket = session.start() ?: return peer.send(CameraBridge.failed(request))
        sessions[key] = session
        updateForeground()
        peer.send(CameraBridge.started(request, fps), listOf(socket))
    }

    // The foreground service keeps the camera open while the Linux window is not in front (a call in the background).
    private fun updateForeground() {
        val intent = Intent(app, LinuxCameraService::class.java)
        runCatching {
            if (sessions.isEmpty()) return@runCatching app.stopService(intent)
            app.startForegroundService(intent)
        }.onFailure { Log.w(TAG, "camera: ${it.message}") }
    }

    private fun watch() {
        if (isWatching) return
        isWatching = true
        listed = readCameras()
        runCatching { cameras.registerAvailabilityCallback(availability, handler) }
            .onFailure { Log.w(TAG, "camera: ${it.message}") }
    }

    private fun refresh() {
        val next = readCameras()
        val removed = listed.keys - next.keys
        val changed = next.values.filter { listed[it.id] != it }
        listed = next
        peers.forEach { peer ->
            removed.forEach { peer.send(CameraBridge.removed(it)) }
            changed.forEach { peer.send(CameraBridge.added(it)) }
        }
    }

    private fun readCameras(): Map<String, CameraInfo> {
        val ids = runCatching { cameras.cameraIdList.toList() }.getOrDefault(emptyList())
        val found = ids.mapNotNull { id -> runCatching { readCamera(id) }.onFailure { Log.w(TAG, "camera $id: ${it.message}") }.getOrNull() }
        return nameAll(found).associateBy { it.id }
    }

    // YUV_420_888's sizes, each with its fastest rate.
    private fun readCamera(id: String): Found? {
        val characteristics = cameras.getCameraCharacteristics(id)
        val map = characteristics.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP) ?: return null
        val ranges = characteristics.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)?.toList().orEmpty()
        val top = ranges.maxOfOrNull { it.upper } ?: DEFAULT_FPS
        val sizes = map.getOutputSizes(ImageFormat.YUV_420_888)?.toList().orEmpty().map {
            CameraSize(it.width, it.height, CameraBridge.maxFpsOf(map.getOutputMinFrameDuration(ImageFormat.YUV_420_888, it), top))
        }
        val facing = characteristics.get(CameraCharacteristics.LENS_FACING) ?: CameraMetadata.LENS_FACING_EXTERNAL
        return Found(id, facing, CameraBridge.orderSizes(sizes)).takeIf { it.sizes.isNotEmpty() }
    }

    // Front and back by their side; a USB camera by its product name when it is the only one; a number for twins.
    private fun nameAll(found: List<Found>): List<CameraInfo> {
        val externals = found.count { it.facing == CameraMetadata.LENS_FACING_EXTERNAL }
        val usbName = readUsbCameraNames().singleOrNull()?.takeIf { externals == 1 }
        val bases = found.map { baseNameOf(it.facing, usbName) }
        return found.mapIndexed { i, camera ->
            val twins = bases.count { it == bases[i] }
            val number = bases.take(i + 1).count { it == bases[i] }
            val name = bases[i].takeIf { twins == 1 } ?: app.getString(R.string.camera_numbered, bases[i], number)
            CameraInfo(camera.id, name, camera.sizes)
        }
    }

    private fun baseNameOf(facing: Int, usbName: String?): String =
        FACING_NAMES[facing]?.let { app.getString(it) }
            ?: usbName?.let { app.getString(R.string.camera_usb_named, it) }
            ?: app.getString(R.string.camera_usb)

    private fun readUsbCameraNames(): List<String> = runCatching {
        app.getSystemService(UsbManager::class.java)?.deviceList?.values.orEmpty()
            .filter { device -> (0 until device.interfaceCount).any { device.getInterface(it).interfaceClass == UsbConstants.USB_CLASS_VIDEO } }
            .mapNotNull { it.productName?.trim()?.takeIf { name -> name.isNotEmpty() } }
    }.getOrDefault(emptyList())

    private companion object {
        const val TAG = "PcWayland"
        const val DEFAULT_FPS = 30
        const val NO_APP_ID = "" // pc-camera does not know which app streams

        val FACING_NAMES = mapOf(
            CameraMetadata.LENS_FACING_FRONT to R.string.camera_front,
            CameraMetadata.LENS_FACING_BACK to R.string.camera_back,
        )
    }
}
