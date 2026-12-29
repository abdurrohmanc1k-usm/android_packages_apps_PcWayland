package org.lineageos.pcwayland

import android.content.Intent
import android.net.Uri
import android.webkit.MimeTypeMap
import org.lineageos.pcwayland.core.OpenWith
import org.lineageos.pcwayland.core.PortalRequest
import java.io.File

/**
 * The Email portal's drafts for Android's mail apps (README, "Portals"): Android's chooser for ACTION_SENDTO, or
 * ACTION_SEND with the attachments, which are copies of the Linux app's files in the cache reached through
 * [OpenProvider] (the compositor's uid cannot grant URI permissions, so the provider hands out random tokens).
 */
class LinuxEmail(private val app: WaylandApp) {
    /** A file the draft carries, as the mail app sees it. */
    class Attachment(val uri: Uri, val type: String)

    // By how many attachments there are: none, one, several.
    private val intents: Map<Int, (List<Attachment>) -> Intent> = mapOf(
        NONE to { _ -> Intent(Intent.ACTION_SENDTO, Uri.parse("mailto:")) },
        ONE to { items -> Intent(Intent.ACTION_SEND).setType(items.single().type).putExtra(Intent.EXTRA_STREAM, items.single().uri) },
        SEVERAL to { items ->
            Intent(Intent.ACTION_SEND_MULTIPLE).setType(items.map { it.type }.distinct().singleOrNull() ?: ANY_TYPE)
                .putParcelableArrayListExtra(Intent.EXTRA_STREAM, ArrayList(items.map { it.uri }))
        },
    )

    /** The new file for an attachment named [name] (unique, in the cache); old drafts' files go first. */
    fun fileFor(name: String): File {
        val folder = File(app.cacheDir, FOLDER).apply { mkdirs() }
        val oldest = System.currentTimeMillis() - KEEP_DAYS * 24 * 3600 * 1000
        folder.listFiles().orEmpty().filter { it.lastModified() < oldest }.forEach(File::delete)
        val unique = File(folder, "${System.nanoTime()}").apply { mkdirs() }
        return File(unique, OpenWith.safeNameOf(name))
    }

    /** The chooser for [request] with [files], ready to start. */
    fun intentOf(request: PortalRequest.Email, files: List<File>): Intent {
        val items = files.map { Attachment(OpenProvider.share(Uri.fromFile(it), it.name, typeOf(it)), typeOf(it)) }
        val draft = intents.getValue(items.size.coerceAtMost(SEVERAL))(items)
            .putExtra(Intent.EXTRA_EMAIL, request.to.toTypedArray())
            .putExtra(Intent.EXTRA_CC, request.cc.toTypedArray())
            .putExtra(Intent.EXTRA_BCC, request.bcc.toTypedArray())
            .putExtra(Intent.EXTRA_SUBJECT, request.subject)
            .putExtra(Intent.EXTRA_TEXT, request.body)
        return Intent.createChooser(draft, null).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    }

    private fun typeOf(file: File): String =
        MimeTypeMap.getSingleton().getMimeTypeFromExtension(file.extension.lowercase()) ?: BINARY_TYPE

    private companion object {
        const val FOLDER = "mail"
        const val KEEP_DAYS = 7L
        const val NONE = 0
        const val ONE = 1
        const val SEVERAL = 2
        const val ANY_TYPE = "*/*"
        const val BINARY_TYPE = "application/octet-stream"
    }
}
