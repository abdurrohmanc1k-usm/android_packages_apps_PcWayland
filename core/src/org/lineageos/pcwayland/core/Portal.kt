package org.lineageos.pcwayland.core

/**
 * The bridge's "portal" service (BRIDGE.md): x11/pc-portal, the containers' xdg-desktop-portal backend, asks
 * Android for what needs it (the document picker, a screenshot, a screen cast, printing, keeping the screen on)
 * and Android answers each request by its id.
 */
object Portal {
    const val SERVICE = "portal"

    /** The portal spec's responses: done, cancelled by the person, ended some other way. */
    const val RESPONSE_OK = 0L
    const val RESPONSE_CANCELLED = 1L
    const val RESPONSE_FAILED = 2L

    /** Bytes of one email attachment Android takes. */
    const val MAX_ATTACHMENT_BYTES = 64L shl 20

    /** Inhibitions a connection may hold at once. */
    const val MAX_INHIBITIONS = 32

    /** The display a screen cast shows when nobody picks another (Display.DEFAULT_DISPLAY). */
    const val CAST_DISPLAY = 0

    /** Screen casts a connection may run at once. */
    const val MAX_CASTS = 4

    /** The portal's persist_mode: 1 is kept until the app's session ends, 2 until the person revokes it. */
    const val PERSIST_WHILE_RUNNING = 1
    const val PERSIST_UNTIL_REVOKED = 2

    /** Shortcuts one bind request may name; remote control sessions a connection may run at once. */
    const val MAX_SHORTCUTS = 32
    const val MAX_REMOTES = 4
}

/**
 * The portals' parent_window: "wayland:<handle>" names a window exported with xdg-foreign (zxdg_exporter_v2); an X11
 * window ("x11:<xid>") or anything else names none Android can place a dialog over.
 */
object PortalParent {
    private const val WAYLAND_PREFIX = "wayland:"
    private val HANDLE = Regex("[A-Za-z0-9._-]{1,128}")

    /** The xdg-foreign handle of [parentWindow]; null for an empty, X11 or malformed one. */
    fun handleOf(parentWindow: String): String? =
        parentWindow.takeIf { it.startsWith(WAYLAND_PREFIX) }?.removePrefix(WAYLAND_PREFIX)?.takeIf { HANDLE.matches(it) }
}

/** A shortcut an app asks for (GlobalShortcuts' BindShortcuts): its id, what it does, the keys it would like. */
data class ShortcutWish(val id: String, val description: String, val trigger: String)

/**
 * A global shortcut the person allowed: the app ([container], [appId], often empty outside Flatpak) and its
 * [shortcutId], with the keys Android takes for it ([trigger], the shortcuts spec's text).
 */
data class ShortcutBinding(
    val container: String,
    val appId: String,
    val shortcutId: String,
    val description: String,
    val trigger: String,
) {
    val keys: ShortcutTrigger? get() = ShortcutTrigger.parse(trigger)

    fun isOf(container: String, appId: String) = this.container == container && this.appId == appId

    fun toJson(): Map<String, Any?> =
        mapOf("container" to container, "app_id" to appId, "id" to shortcutId, "description" to description, "trigger" to trigger)

    companion object {
        /** The stored list (toJson's objects in an array); empty when it cannot be read. */
        fun parseList(text: String?): List<ShortcutBinding> =
            (text?.let(Json::parseOrNull) as? List<*>).orEmpty().mapNotNull { item ->
                val map = item as? Map<*, *> ?: return@mapNotNull null
                val fields = listOf("container", "app_id", "id", "description", "trigger").map { map[it] as? String ?: return@mapNotNull null }
                ShortcutBinding(fields[0], fields[1], fields[2], fields[3], fields[4])
            }

        fun write(bindings: List<ShortcutBinding>): String = Json.write(bindings.map { it.toJson() })
    }
}

/** An app of AppChooser's list: its desktop file id and the name the person reads. */
data class AppChoice(val id: String, val name: String)

/** What a container's pc-portal asked for; [id] is pc-portal's, unique on its connection. */
sealed interface PortalRequest {
    val id: Long

    /** The portal's parent_window of the app's window ("wayland:<handle>"); empty when it named none. */
    val parentWindow: String get() = ""

    /** Files (or one folder) to open, through Android's document picker. */
    data class OpenFiles(
        override val id: Long,
        val home: String,
        val title: String,
        val isMultiple: Boolean,
        val isDirectory: Boolean,
        val mimeTypes: List<String>,
        override val parentWindow: String = "",
    ) : PortalRequest

    /** A file to save, named [name], made by the picker in the person's storage. */
    data class SaveFile(
        override val id: Long,
        val home: String,
        val title: String,
        val name: String,
        val mimeType: String,
        override val parentWindow: String = "",
    ) : PortalRequest

    /** Files named [names] to save in one folder of the storage, which the person picks; the picker's folder gets them made. */
    data class SaveFiles(
        override val id: Long,
        val home: String,
        val title: String,
        val names: List<String>,
        override val parentWindow: String = "",
    ) : PortalRequest

    /** The screen, saved into the home's Pictures/Screenshots. */
    data class Screenshot(override val id: Long, val home: String) : PortalRequest

    /** The eyedropper: the person taps a pixel of the display's picture (Screenshot's PickColor). */
    data class PickColor(override val id: Long) : PortalRequest

    /**
     * AppChooser: the person picks one of [choices] (the last one chosen, [lastChoice], first). The answer is the
     * chosen id.
     */
    data class ChooseApp(
        override val id: Long,
        val appId: String,
        val choices: List<AppChoice>,
        override val parentWindow: String = "",
    ) : PortalRequest

    /**
     * A draft for an Android mail app: the recipients, the text, and the files in the line's fds ([attachmentNames] side
     * by side with them, empty when the app gave no path).
     */
    data class Email(
        override val id: Long,
        val to: List<String>,
        val cc: List<String>,
        val bcc: List<String>,
        val subject: String,
        val body: String,
        val attachmentNames: List<String>,
    ) : PortalRequest

    /**
     * Who the person is (Account's GetUserInformation): the Android user's name and photo, once the person agrees. [reason] is
     * the app's, in its words; [home] is where the photo is saved.
     */
    data class Account(
        override val id: Long,
        val home: String,
        val appId: String,
        val reason: String,
        override val parentWindow: String = "",
    ) : PortalRequest

    /**
     * Location fixes for a GeoClue client of the container ([accuracy] is GeoClue's level, 0 to 5), until [LocationStop] of the
     * same id: one fix at most every [timeSeconds] and [distanceMeters]. They come as [PortalReplies.location].
     */
    data class LocationStart(
        override val id: Long,
        val appId: String,
        val accuracy: Int,
        val distanceMeters: Long,
        val timeSeconds: Long,
    ) : PortalRequest

    data class LocationStop(override val id: Long) : PortalRequest

    /** The picture in the line's fd as the Android wallpaper, once the person agrees: [setOn] is "background", "lockscreen" or "both". */
    data class Wallpaper(override val id: Long, val setOn: String, override val parentWindow: String = "") : PortalRequest

    /** The PDF in the line's fd, for Android's print framework. */
    data class Print(override val id: Long, val title: String, override val parentWindow: String = "") : PortalRequest

    /** Keeps the screen on ([isIdle]) or the device awake ([isSuspend]) until [Uninhibit] of the same id. */
    data class Inhibit(override val id: Long, val isIdle: Boolean, val isSuspend: Boolean) : PortalRequest

    data class Uninhibit(override val id: Long) : PortalRequest

    /**
     * A whole display for a Linux app's screen cast (ScreenCast's Start), once the person agrees. [appId] is the
     * app's, as xdg-desktop-portal knows it (often empty outside Flatpak). [display] is the one the app named; null
     * lets the person pick. [cursor] is what the app asked for, [persistMode] the portal's persist_mode (0 ask
     * every time, 1 until the app ends, 2 until revoked) and [restoreToken] what Android gave the app last time.
     */
    data class ScreenCastStart(
        override val id: Long,
        val appId: String,
        val display: Int?,
        val cursor: CastCursor = CastCursor.HIDDEN,
        val persistMode: Int = 0,
        val restoreToken: String = "",
        override val parentWindow: String = "",
    ) : PortalRequest

    /** The cast that [ScreenCastStart] of the same id started is over (the portal session closed). */
    data class ScreenCastStop(override val id: Long) : PortalRequest

    /** Global shortcuts the app wants (BindShortcuts): the person allows the ones Android does not know yet. */
    data class ShortcutsBind(
        override val id: Long,
        val appId: String,
        val shortcuts: List<ShortcutWish>,
        override val parentWindow: String = "",
    ) : PortalRequest

    /** The app's bindings, without a dialog (ListShortcuts before BindShortcuts). */
    data class ShortcutsList(override val id: Long, val appId: String) : PortalRequest

    /** The shortcut ids the app's sessions hold now (none: they are free again). No answer. */
    data class ShortcutsActive(override val id: Long, val appId: String, val shortcutIds: List<String>) : PortalRequest

    /** ConfigureShortcuts: the app's bindings shown to the person, who can remove them. No answer. */
    data class ShortcutsConfigure(override val id: Long, val appId: String) : PortalRequest

    /** RemoteDesktop's Start: the app may type into the focused Linux window of its container, once the person agrees. */
    data class RemoteStart(override val id: Long, val appId: String, override val parentWindow: String = "") : PortalRequest

    /** A key of the remote session [id]: an evdev code, or an X keysym when [isKeysym]. No answer. */
    data class RemoteKey(override val id: Long, val value: Int, val isKeysym: Boolean, val isPressed: Boolean) : PortalRequest

    /** The remote session [id] is over: its keys are released and its notification goes. No answer. */
    data class RemoteStop(override val id: Long) : PortalRequest

    /** A permission question of xdg-desktop-portal, in the Linux side's words; empty labels take Android's. */
    data class Access(
        override val id: Long,
        val title: String,
        val subtitle: String,
        val body: String,
        val denyLabel: String,
        val grantLabel: String,
        override val parentWindow: String = "",
    ) : PortalRequest

    /**
     * The Camera portal's question (xdg-desktop-portal asks it through Access): answered with the container's camera
     * answer, which Android asks for once per container and keeps (LinuxCameraAccess).
     */
    data class CameraAccess(override val id: Long, val appId: String) : PortalRequest

    companion object {
        private const val MAX_TYPES = 32
        private const val MAX_SAVE_FILES = 64
        private const val MAX_CHOICES = 64
        private const val MAX_RECIPIENTS = 64
        private const val MAX_BODY_CHARS = 24_576
        private const val MAX_TEXT_CHARS = 1000
        private const val MAX_APP_ID_CHARS = 255
        private const val MAX_TOKEN_CHARS = 64
        private val HOME = Regex("/home/[a-z_][a-z0-9_.-]{0,31}|" + Regex.escape(OpenWith.ANDROID_STORAGE))
        private val MIME = Regex("[a-z0-9.+*-]+/[a-z0-9.+*-]+")
        private val ANY_FILE = listOf("*/*")

        private val READERS: Map<String, (BridgeMessage, Long) -> PortalRequest?> = mapOf(
            "open_file" to { m, id ->
                homeOf(m)?.let {
                    OpenFiles(id, it, titleOf(m), m.flag("multiple"), m.flag("directory"), typesOf(m), parentOf(m))
                }
            },
            "save_file" to { m, id ->
                homeOf(m)?.let {
                    SaveFile(id, it, titleOf(m), OpenWith.safeNameOf(m.string("name").orEmpty()), mimeOf(m), parentOf(m))
                }
            },
            "save_files" to { m, id ->
                val names = stringsOf(m, "names").map(OpenWith::safeNameOf).take(MAX_SAVE_FILES)
                homeOf(m)?.let { SaveFiles(id, it, titleOf(m), names, parentOf(m)) }?.takeIf { names.isNotEmpty() }
            },
            "screenshot" to { m, id -> homeOf(m)?.let { Screenshot(id, it) } },
            "choose_app" to { m, id ->
                ChooseApp(id, appIdOf(m), choicesOf(m), parentOf(m)).takeIf { it.choices.isNotEmpty() }
            },
            "email" to { m, id ->
                Email(
                    id, stringsOf(m, "addresses").take(MAX_RECIPIENTS), stringsOf(m, "cc").take(MAX_RECIPIENTS),
                    stringsOf(m, "bcc").take(MAX_RECIPIENTS), textOf(m, "subject"),
                    m.string("body").orEmpty().take(MAX_BODY_CHARS), stringsOf(m, "names").take(Bridge.MAX_FDS_PER_LINE),
                )
            },
            "account" to { m, id -> homeOf(m)?.let { Account(id, it, appIdOf(m), textOf(m, "reason"), parentOf(m)) } },
            "location_start" to { m, id ->
                LocationStart(id, appIdOf(m), (m.long("accuracy") ?: 0L).toInt(), m.long("distance") ?: 0L, m.long("time") ?: 0L)
            },
            "location_stop" to { _, id -> LocationStop(id) },
            "wallpaper" to { m, id -> Wallpaper(id, textOf(m, "set_on"), parentOf(m)) },
            "pick_color" to { _, id -> PickColor(id) },
            "print" to { m, id -> Print(id, titleOf(m), parentOf(m)) },
            "inhibit" to { m, id -> Inhibit(id, m.flag("idle"), m.flag("suspend")).takeIf { it.isIdle || it.isSuspend } },
            "uninhibit" to { _, id -> Uninhibit(id) },
            "screencast_start" to { m, id ->
                ScreenCastStart(
                    id, appIdOf(m), m.long("display")?.takeIf { it >= 0 }?.toInt(), CastCursor.of(m.string("cursor_mode")),
                    (m.long("persist_mode") ?: 0L).toInt().coerceIn(0, Portal.PERSIST_UNTIL_REVOKED),
                    textOf(m, "restore_token").take(MAX_TOKEN_CHARS), parentOf(m),
                )
            },
            "screencast_stop" to { _, id -> ScreenCastStop(id) },
            "shortcuts_bind" to { m, id -> ShortcutsBind(id, appIdOf(m), wishesOf(m), parentOf(m)) },
            "shortcuts_list" to { m, id -> ShortcutsList(id, appIdOf(m)) },
            "shortcuts_active" to { m, id ->
                ShortcutsActive(id, appIdOf(m), stringsOf(m, "ids").distinct().take(Portal.MAX_SHORTCUTS))
            },
            "shortcuts_configure" to { m, id -> ShortcutsConfigure(id, appIdOf(m)) },
            "remote_start" to { m, id -> RemoteStart(id, appIdOf(m), parentOf(m)).takeIf { m.flag("keyboard") } },
            "remote_key" to { m, id ->
                val keysym = m.long("keysym")
                (keysym ?: m.long("keycode"))?.let { RemoteKey(id, it.toInt(), keysym != null, m.flag("pressed")) }
            },
            "remote_stop" to { _, id -> RemoteStop(id) },
            "camera_access" to { m, id -> CameraAccess(id, appIdOf(m)) },
            "access" to { m, id ->
                Access(
                    id, titleOf(m), textOf(m, "subtitle"), textOf(m, "body"), textOf(m, "deny_label"), textOf(m, "grant_label"),
                    parentOf(m),
                )
            },
        )

        /** Null for an unknown verb, a line without an id, or a home that is not /home/<user>. */
        fun of(message: BridgeMessage): PortalRequest? {
            val id = message.long("id")?.takeIf { it >= 0 } ?: return null
            return READERS[message.verb]?.invoke(message, id)
        }

        private fun homeOf(message: BridgeMessage) = message.string("home")?.takeIf { HOME.matches(it) && ".." !in it }

        private fun titleOf(message: BridgeMessage) = textOf(message, "title")

        private fun parentOf(message: BridgeMessage) = textOf(message, "parent_window")

        private fun appIdOf(message: BridgeMessage) = textOf(message, "app_id").take(MAX_APP_ID_CHARS)

        private fun stringsOf(message: BridgeMessage, key: String) =
            message.list(key).map { (it as? String).orEmpty().take(MAX_TEXT_CHARS) }

        // ids, descriptions and triggers side by side; a shortcut without an id is dropped.
        private fun wishesOf(message: BridgeMessage): List<ShortcutWish> {
            val descriptions = stringsOf(message, "descriptions")
            val triggers = stringsOf(message, "triggers")
            return stringsOf(message, "ids").mapIndexedNotNull { i, id ->
                ShortcutWish(id, descriptions.getOrElse(i) { "" }, triggers.getOrElse(i) { "" }).takeIf { id.isNotEmpty() }
            }.distinctBy { it.id }.take(Portal.MAX_SHORTCUTS)
        }

        // ids and names side by side; the last choice goes first, and a nameless app is shown by its id.
        private fun choicesOf(message: BridgeMessage): List<AppChoice> {
            val names = stringsOf(message, "names")
            val last = textOf(message, "last_choice")
            return stringsOf(message, "choices").mapIndexedNotNull { i, id ->
                AppChoice(id, names.getOrElse(i) { "" }.ifEmpty { id }).takeIf { id.isNotEmpty() }
            }.distinctBy { it.id }.take(MAX_CHOICES).sortedByDescending { it.id == last }
        }

        private fun textOf(message: BridgeMessage, key: String) = message.string(key).orEmpty().take(MAX_TEXT_CHARS)

        private fun mimeOf(message: BridgeMessage) = message.string("mime")?.lowercase()?.takeIf { MIME.matches(it) }.orEmpty()

        private fun typesOf(message: BridgeMessage): List<String> =
            message.list("types").filterIsInstance<String>().map { it.lowercase() }.filter { MIME.matches(it) }
                .distinct().take(MAX_TYPES).ifEmpty { ANY_FILE }
    }
}

/**
 * Android's look as the Settings portal serves it (org.freedesktop.appearance): dark mode, the accent
 * ("#rrggbb", Monet's system_accent1_500) and high contrast.
 */
data class PortalAppearance(val isDark: Boolean, val accent: String?, val isHighContrast: Boolean) {
    companion object {
        /** UiModeManager.getContrast's level for "high" (standard 0, medium 0.5). */
        private const val HIGH_CONTRAST_LEVEL = 1f

        fun isHighContrast(contrastLevel: Float) = contrastLevel >= HIGH_CONTRAST_LEVEL
    }
}

object PortalReplies {
    /** color-scheme: 1 prefers dark, 2 prefers light. contrast: 0 normal, 1 high. */
    private const val PREFER_DARK = 1L
    private const val PREFER_LIGHT = 2L

    fun response(id: Long, response: Long, paths: List<String> = emptyList()) = BridgeMessage(
        "${Portal.SERVICE}.response",
        mapOf("id" to id, "response" to response, "paths" to paths),
    )

    /** A request the person answered with one value: [key] is the member pc-portal reads it from (a color, a choice). */
    fun picked(id: Long, key: String, value: String) = BridgeMessage(
        "${Portal.SERVICE}.response",
        mapOf("id" to id, "response" to Portal.RESPONSE_OK, "paths" to emptyList<String>(), key to value),
    )

    /** The person's name, and the photo's path in [paths] (none without one). */
    fun account(id: Long, name: String, paths: List<String>) = BridgeMessage(
        "${Portal.SERVICE}.response",
        mapOf("id" to id, "response" to Portal.RESPONSE_OK, "paths" to paths, "name" to name),
    )

    /** A fix of the location client [id]; GeoClue's unknown values (-1, or no altitude) are left out. */
    fun location(id: Long, fix: LocationFix) = BridgeMessage(
        "${Portal.SERVICE}.location",
        listOfNotNull(
            "id" to id, "latitude" to fix.latitude, "longitude" to fix.longitude, "time" to fix.millis,
            fix.accuracy?.let { "accuracy" to it }, fix.altitude?.let { "altitude" to it },
            fix.speed?.let { "speed" to it }, fix.heading?.let { "heading" to it },
        ).toMap(),
    )

    /** Android cannot give the location client [id] fixes (no permission, location off). */
    fun locationStopped(id: Long) = BridgeMessage("${Portal.SERVICE}.location_stopped", mapOf("id" to id))

    /**
     * A screen cast started: the mirror's size and position, the cursor mode it really has (a metadata cast that
     * could not hide the pointer is an embedded one), the [restoreToken] to remember it by and the persist mode it
     * got ("", 0 when nothing is remembered); the line carries the cast socket (BRIDGE.md, "The cast socket").
     */
    fun castStarted(id: Long, width: Int, height: Int, cursor: CastCursor, restoreToken: String, persistMode: Int) = BridgeMessage(
        "${Portal.SERVICE}.response",
        mapOf(
            "id" to id, "response" to Portal.RESPONSE_OK, "paths" to emptyList<String>(),
            "width" to width.toLong(), "height" to height.toLong(), "cursor_mode" to cursor.wire,
            "restore_token" to restoreToken, "persist_mode" to persistMode.toLong(),
        ),
    )

    /** The shortcuts bound or listed (BRIDGE.md, "portal.shortcuts_bind"): ids, descriptions, keys as read. */
    fun shortcuts(id: Long, response: Long, bindings: List<ShortcutBinding>) = BridgeMessage(
        "${Portal.SERVICE}.response",
        mapOf("id" to id, "response" to response, "paths" to emptyList<String>()) + shortcutFieldsOf(bindings),
    )

    /** A held shortcut's key went down ([isActivated]) or up. */
    fun shortcut(appId: String, shortcutId: String, isActivated: Boolean) = BridgeMessage(
        "${Portal.SERVICE}.shortcut",
        mapOf("app_id" to appId, "shortcut" to shortcutId, "activated" to isActivated),
    )

    /** What remains of the app's bindings after the person removed some. */
    fun shortcutsChanged(appId: String, bindings: List<ShortcutBinding>) = BridgeMessage(
        "${Portal.SERVICE}.shortcuts_changed",
        mapOf<String, Any?>("app_id" to appId) + shortcutFieldsOf(bindings),
    )

    /** The person stopped the remote session [id] (its notification's Stop). */
    fun remoteStopped(id: Long) = BridgeMessage("${Portal.SERVICE}.remote_stopped", mapOf("id" to id))

    private fun shortcutFieldsOf(bindings: List<ShortcutBinding>): Map<String, Any?> = mapOf(
        "ids" to bindings.map { it.shortcutId },
        "descriptions" to bindings.map { it.description },
        "triggers" to bindings.map { it.keys?.label.orEmpty() },
    )

    fun settings(appearance: PortalAppearance) = BridgeMessage(
        "${Portal.SERVICE}.settings",
        listOfNotNull(
            "color_scheme" to if (appearance.isDark) PREFER_DARK else PREFER_LIGHT,
            appearance.accent?.let { "accent" to it },
            "contrast" to if (appearance.isHighContrast) 1L else 0L,
        ).toMap(),
    )
}

/** One position, in the units GeoClue uses (degrees, meters, meters per second); null for what Android does not know. */
data class LocationFix(
    val latitude: Double,
    val longitude: Double,
    val millis: Long,
    val accuracy: Double?,
    val altitude: Double?,
    val speed: Double?,
    val heading: Double?,
)

/** Which Android location providers serve a GeoClue accuracy level, best first. */
object LocationProviders {
    /** GeoClue's levels: 0 none, 1 country, 2 city, 3 neighborhood, 4 street, 5 exact. */
    private const val CITY = 2
    private val COARSE = listOf("fused", "network", "passive")
    private val FINE = listOf("fused", "gps", "network", "passive")

    fun forAccuracy(level: Int): List<String> = when {
        level <= 0 -> emptyList()
        level <= CITY -> COARSE
        else -> FINE
    }
}

/** The eyedropper's answer: "#rrggbb" of an ARGB pixel. */
object PortalColors {
    fun hexOf(argb: Int) = "#%06x".format(argb and 0xffffff)
}

/** Where the portal's files are, in Android's storage and in the containers' shared home. */
object PortalFiles {
    /** ExternalStorageProvider's id of the user's own storage (/storage/emulated/<user>), the shared home. */
    const val STORAGE_ROOT = "primary"
    val SCREENSHOT_FOLDER = listOf("Pictures", "Screenshots")
    private val PDF_MAGIC = "%PDF-".toByteArray()

    /** The container path of a document of the user's storage ("primary:Download/a.txt"); null elsewhere. */
    fun containerPathOfDocument(documentId: String, home: String): String? {
        if (!documentId.startsWith("$STORAGE_ROOT:")) return null
        val parts = documentId.substringAfter(':').split('/').filter { it.isNotEmpty() && it != "." }
        if (".." in parts) return null
        return (listOf(home.trimEnd('/')) + parts).joinToString("/")
    }

    fun screenshotNameOf(year: Int, month: Int, day: Int, hour: Int, minute: Int, second: Int) =
        "Screenshot_%04d%02d%02d-%02d%02d%02d.png".format(year, month, day, hour, minute, second)

    /** Android prints PDF only: GTK and Qt send PDF through the portal. */
    fun isPdf(head: ByteArray) = head.size >= PDF_MAGIC.size && head.copyOf(PDF_MAGIC.size).contentEquals(PDF_MAGIC)
}

/** What a screen cast does with the pointer (ScreenCast's cursor_mode, as BRIDGE.md names them). */
enum class CastCursor(val wire: String) {
    /** The pointer is not in the picture. */
    HIDDEN("hidden"),

    /** Android's own pointer is part of the picture. */
    EMBEDDED("embedded"),

    /** The pointer is not in the picture; its place and look come with each frame. */
    METADATA("metadata"),
    ;

    /** True when the picture must come without Android's pointer. */
    val isPointerOutOfPicture get() = this != EMBEDDED

    companion object {
        fun of(wire: String?) = entries.firstOrNull { it.wire == wire } ?: HIDDEN
    }
}
