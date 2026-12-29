package org.lineageos.pcwayland

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.graphics.Bitmap
import android.media.AudioManager
import android.media.MediaMetadata
import android.media.session.MediaSession
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.util.Log
import org.lineageos.pcwayland.core.BridgeMessage
import org.lineageos.pcwayland.core.MprisArt
import org.lineageos.pcwayland.core.MprisControls
import org.lineageos.pcwayland.core.MprisPlayer
import org.lineageos.pcwayland.core.MprisStatus
import org.lineageos.pcwayland.core.TrayIcon
import org.lineageos.pcwayland.core.TrayIconFormat
import java.io.FileDescriptor

/**
 * The containers' media players in Android (the bridge's "mpris" service, BRIDGE.md; pc-mpris in the
 * containers watches org.mpris.MediaPlayer2.*). Each player is one MediaSession, so it shows in Android's media
 * controls, on the lock screen and on Bluetooth and headset buttons; what the person presses goes back to the
 * container's pc-mpris. Unplugging the headphones pauses the players that are playing (BECOMING_NOISY).
 *
 * No audio focus is requested: the containers' sound reaches Android through [AudioOut]'s stream, which holds
 * none for any app, and a player that took focus here would silence the others for sound it does not make.
 */
class LinuxMpris(private val context: Context) : BridgeHandler {
    private data class Key(val container: String, val id: String)

    /** The MediaSession of a player, with what of it is not in the session's own state. */
    private class Shown(val session: MediaSession, var player: MprisPlayer, var art: Bitmap?)

    override val service = MprisPlayer.SERVICE

    // Guarded by this: the bridge's thread fills them, the session's callbacks and the noisy broadcast read them.
    private val owners = HashMap<String, BridgePeer>()
    private val shown = HashMap<Key, Shown>()
    private var isListeningNoisy = false

    private val main = Handler(Looper.getMainLooper())

    private val verbs: Map<String, (BridgePeer, BridgeMessage, List<FileDescriptor>) -> Unit> = mapOf(
        "player" to ::onPlayer,
        "gone" to { peer: BridgePeer, message: BridgeMessage, _: List<FileDescriptor> ->
            message.string("id")?.let { synchronized(this) { remove(Key(peer.container, it)) } }
            Unit
        },
    )

    private val noisyReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = pauseAll()
    }

    // A new pc-mpris of the container: what an earlier one showed can no longer be answered, and it sends again
    // the players it has.
    override fun onHello(peer: BridgePeer) {
        synchronized(this) {
            removeAll(peer.container)
            owners[peer.container] = peer
        }
    }

    override fun onDisconnected(peer: BridgePeer) {
        synchronized(this) {
            if (owners[peer.container] !== peer) return
            owners.remove(peer.container)
            removeAll(peer.container)
        }
    }

    override fun onMessage(peer: BridgePeer, message: BridgeMessage, fds: List<FileDescriptor>) {
        val verb = verbs[message.verb]
        if (verb == null) {
            Log.w(TAG, "mpris: $peer: ${message.type} unknown")
            return
        }
        verb(peer, message, fds)
    }

    private fun onPlayer(peer: BridgePeer, message: BridgeMessage, fds: List<FileDescriptor>) {
        val player = MprisPlayer.of(message) ?: return
        val decoded = artOf(player.art, fds)
        synchronized(this) {
            val key = Key(peer.container, player.id)
            val entry = shown.getOrPut(key) { open(key) }
            entry.art = if (player.art is MprisArt.Unchanged) entry.art else decoded
            entry.player = player
            show(entry)
            listenNoisy()
        }
    }

    // A picture is read here, in the line's turn: its file is closed once the line is handled.
    private fun artOf(art: MprisArt, fds: List<FileDescriptor>): Bitmap? {
        val fd = (art as? MprisArt.Changed)?.fd ?: return null
        val bytes = BridgeFiles.read(fds.getOrNull(fd) ?: return null, MAX_ART_BYTES) ?: return null
        return IconBitmaps.decode(TrayIcon(TrayIconFormat.Png, 0, 0, bytes), ART_PX)
    }

    private fun open(key: Key): Shown {
        val session = MediaSession(context, TAG_PREFIX + key.container + "/" + key.id)
        session.setCallback(controls(key), main)
        return Shown(session, EMPTY_PLAYER, null)
    }

    // Each button of Android's controls is one control of pc-mpris, by the same table.
    private fun controls(key: Key) = object : MediaSession.Callback() {
        override fun onPlay() = send(key, MprisControls.PLAY)
        override fun onPause() = send(key, MprisControls.PAUSE)
        override fun onSkipToNext() = send(key, MprisControls.NEXT)
        override fun onSkipToPrevious() = send(key, MprisControls.PREVIOUS)
        override fun onStop() = send(key, MprisControls.STOP)
        override fun onSeekTo(pos: Long) = send(key, MprisControls.SEEK, pos)
    }

    private fun send(key: Key, action: String, positionMs: Long = 0) {
        synchronized(this) { owners[key.container]?.send(MprisControls.of(key.id, action, positionMs)) }
    }

    private fun show(entry: Shown) {
        val player = entry.player
        entry.session.setMetadata(metadataOf(player, entry.art))
        entry.session.setPlaybackState(stateOf(player))
        entry.session.isActive = true
    }

    private fun metadataOf(player: MprisPlayer, art: Bitmap?): MediaMetadata =
        MediaMetadata.Builder()
            .putString(MediaMetadata.METADATA_KEY_TITLE, player.title.ifEmpty { player.identity })
            .putString(MediaMetadata.METADATA_KEY_ARTIST, player.artist.ifEmpty { player.identity })
            .putString(MediaMetadata.METADATA_KEY_ALBUM, player.album)
            .putString(MediaMetadata.METADATA_KEY_DISPLAY_DESCRIPTION, player.identity)
            .putLong(MediaMetadata.METADATA_KEY_DURATION, player.durationMs.takeIf { it > 0 } ?: UNKNOWN_DURATION)
            .putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, art)
            .build()

    private fun stateOf(player: MprisPlayer): PlaybackState {
        val state = STATES[player.status] ?: PlaybackState.STATE_STOPPED
        val speed = if (player.isPlaying) player.rateMilli / RATE_UNIT else 0f
        return PlaybackState.Builder()
            .setActions(actionsOf(player))
            .setState(state, player.positionMs, speed)
            .build()
    }

    private fun actionsOf(player: MprisPlayer): Long =
        listOf(
            player.canPlay to PlaybackState.ACTION_PLAY,
            player.canPause to PlaybackState.ACTION_PAUSE,
            player.canPlay to PlaybackState.ACTION_PLAY_PAUSE,
            player.canNext to PlaybackState.ACTION_SKIP_TO_NEXT,
            player.canPrevious to PlaybackState.ACTION_SKIP_TO_PREVIOUS,
            player.canSeek to PlaybackState.ACTION_SEEK_TO,
            true to PlaybackState.ACTION_STOP,
        ).filter { it.first }.fold(0L) { mask, action -> mask or action.second }

    // With the lock held.
    private fun remove(key: Key) {
        shown.remove(key)?.let(::release)
        if (shown.isEmpty()) unlistenNoisy()
    }

    // With the lock held.
    private fun removeAll(container: String) {
        shown.keys.filter { it.container == container }.forEach(::remove)
    }

    private fun release(entry: Shown) {
        entry.session.isActive = false
        entry.session.release()
    }

    // The headphones came out (or the Bluetooth sink went): what is playing stops, as a phone's player does.
    private fun pauseAll() {
        synchronized(this) { shown.filterValues { it.player.isPlaying }.keys.forEach { send(it, MprisControls.PAUSE) } }
    }

    private fun listenNoisy() {
        if (isListeningNoisy) return
        isListeningNoisy = true
        context.registerReceiver(noisyReceiver, IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY))
    }

    private fun unlistenNoisy() {
        if (!isListeningNoisy) return
        isListeningNoisy = false
        context.unregisterReceiver(noisyReceiver)
    }

    companion object {
        private const val TAG = "PcWayland"
        private const val TAG_PREFIX = "linux:"
        private const val ART_PX = 512
        private const val MAX_ART_BYTES = 8L shl 20
        private const val RATE_UNIT = 1000f
        private const val UNKNOWN_DURATION = -1L

        private val STATES = mapOf(
            MprisStatus.PLAYING to PlaybackState.STATE_PLAYING,
            MprisStatus.PAUSED to PlaybackState.STATE_PAUSED,
            MprisStatus.STOPPED to PlaybackState.STATE_STOPPED,
        )

        private val EMPTY_PLAYER = MprisPlayer("", "", "", "", "", "", 0, 0, 1000, MprisStatus.STOPPED, false, false, false, false, false, MprisArt.Unchanged)
    }
}
