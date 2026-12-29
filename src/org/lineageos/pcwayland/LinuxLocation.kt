package org.lineageos.pcwayland

import android.Manifest
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.util.Log
import org.lineageos.pcwayland.core.LocationFix
import org.lineageos.pcwayland.core.LocationProviders
import org.lineageos.pcwayland.core.PortalReplies
import org.lineageos.pcwayland.core.PortalRequest
import java.util.concurrent.ConcurrentHashMap

/**
 * The fixes of Android's LocationManager for the containers' GeoClue clients (README, "Portals"), through the
 * bridge's "portal" service. One listener per running client, on the provider the accuracy asked for, with the time
 * and distance it asked for; they go with the client's stop or its connection. Without Android's location
 * permission (asked in [PortalActivity]) or with location off in Settings, the client is told it cannot run.
 */
class LinuxLocation(private val app: WaylandApp) {
    private val manager = app.getSystemService(LocationManager::class.java)
    private val listeners = ConcurrentHashMap<Pair<BridgePeer, Long>, LocationListener>()

    fun hasPermission() = PERMISSIONS.any { app.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }

    fun isEnabled() = manager.isLocationEnabled

    /** Starts the client; false when it cannot run (the caller tells the peer). */
    fun start(peer: BridgePeer, request: PortalRequest.LocationStart): Boolean {
        stop(peer, request.id)
        val provider = LocationProviders.forAccuracy(request.accuracy).firstOrNull { it in manager.getProviders(true) }
        if (provider == null || !hasPermission() || !isEnabled()) return false
        val listener = LocationListener { send(peer, request.id, it) }
        listeners[peer to request.id] = listener
        return runCatching {
            manager.requestLocationUpdates(provider, request.timeSeconds * MILLIS, request.distanceMeters.toFloat(), app.mainExecutor, listener)
            manager.getLastKnownLocation(provider)?.let { send(peer, request.id, it) }
            true
        }.onFailure {
            Log.w(TAG, "portal: location: ${it.message}")
            stop(peer, request.id)
        }.getOrDefault(false)
    }

    fun stop(peer: BridgePeer, id: Long) {
        listeners.remove(peer to id)?.let { manager.removeUpdates(it) }
    }

    fun onDisconnected(peer: BridgePeer) {
        listeners.keys.filter { it.first == peer }.forEach { stop(it.first, it.second) }
    }

    private fun send(peer: BridgePeer, id: Long, location: Location) = peer.send(PortalReplies.location(id, fixOf(location)))

    private fun fixOf(location: Location) = LocationFix(
        location.latitude, location.longitude, location.time,
        location.accuracy.toDouble().takeIf { location.hasAccuracy() },
        location.altitude.takeIf { location.hasAltitude() },
        location.speed.toDouble().takeIf { location.hasSpeed() },
        location.bearing.toDouble().takeIf { location.hasBearing() },
    )

    companion object {
        private const val TAG = "PcWayland"
        private const val MILLIS = 1000L
        val PERMISSIONS = arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
    }
}
