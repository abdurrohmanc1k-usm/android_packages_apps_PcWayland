package org.lineageos.pcwayland.core

/** Where a Linux player is: MPRIS's PlaybackStatus, as pc-mpris sends it. */
object MprisStatus {
    const val PLAYING = "Playing"
    const val PAUSED = "Paused"
    const val STOPPED = "Stopped"
}

/** What a picture change of a player says: nothing new, no picture any more, or a new one in the line's file [fd]. */
sealed interface MprisArt {
    data object Unchanged : MprisArt

    data object Cleared : MprisArt

    data class Changed(val fd: Int) : MprisArt
}

/**
 * A container's media player (org.mpris.MediaPlayer2.*) as pc-mpris sends it ("mpris.player", BRIDGE.md): the
 * whole state each time, except the picture, which travels only when it changed. Times are in milliseconds.
 * [id] is the player's bus name, unique in its container.
 */
data class MprisPlayer(
    val id: String,
    val identity: String,
    val desktopEntry: String,
    val title: String,
    val artist: String,
    val album: String,
    val durationMs: Long,
    val positionMs: Long,
    /** Playback speed times 1000 (1000 is normal). */
    val rateMilli: Int,
    val status: String,
    val canPlay: Boolean,
    val canPause: Boolean,
    val canNext: Boolean,
    val canPrevious: Boolean,
    val canSeek: Boolean,
    val art: MprisArt,
) {
    val isPlaying get() = status == MprisStatus.PLAYING

    companion object {
        const val SERVICE = "mpris"
        const val PLAYER = "mpris.player"
        const val GONE = "mpris.gone"
        const val CONTROL = "mpris.control"

        /** Null for a line without a player id. */
        fun of(message: BridgeMessage): MprisPlayer? {
            val id = message.string("id")?.takeIf { it.isNotEmpty() } ?: return null
            return MprisPlayer(
                id,
                message.string("identity").orEmpty(),
                message.string("desktop_entry").orEmpty(),
                message.string("title").orEmpty(),
                message.string("artist").orEmpty(),
                message.string("album").orEmpty(),
                message.long("length_ms")?.coerceAtLeast(0) ?: 0,
                message.long("position_ms")?.coerceAtLeast(0) ?: 0,
                message.long("rate_milli")?.toInt() ?: 1000,
                message.string("status") ?: MprisStatus.STOPPED,
                message.flag("can_play"),
                message.flag("can_pause"),
                message.flag("can_next"),
                message.flag("can_previous"),
                message.flag("can_seek"),
                artOf(message),
            )
        }

        // "art" absent: unchanged; null: none; an object with the fd of the picture.
        private fun artOf(message: BridgeMessage): MprisArt {
            if ("art" !in message.fields) return MprisArt.Unchanged
            val fd = (message.map("art")?.get("fd") as? Long)?.toInt()
            return if (fd != null && fd in 0 until message.fdCount) MprisArt.Changed(fd) else MprisArt.Cleared
        }
    }
}

/** What goes back to pc-mpris ("mpris.control"). */
object MprisControls {
    const val PLAY = "play"
    const val PAUSE = "pause"
    const val NEXT = "next"
    const val PREVIOUS = "previous"
    const val STOP = "stop"
    const val SEEK = "seek"

    fun of(id: String, action: String, positionMs: Long = 0) = BridgeMessage(
        MprisPlayer.CONTROL,
        mapOf("id" to id, "action" to action, "position_ms" to positionMs),
    )
}
