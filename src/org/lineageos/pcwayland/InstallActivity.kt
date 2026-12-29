package org.lineageos.pcwayland

import android.app.Activity
import android.app.AlertDialog
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.widget.Toast
import org.lineageos.pcwayland.core.DaemonResult
import org.lineageos.pcwayland.core.InstallTarget
import org.lineageos.pcwayland.core.LinuxContainer
import org.lineageos.pcwayland.core.LinuxInstall
import org.lineageos.pcwayland.core.OpenWith
import org.lineageos.pcwayland.core.PackageKind

/**
 * "Install with Linux" for a .deb, .rpm, .flatpakref or .AppImage opened from Android (README, "Installing
 * packages"). Asks which container when there are several, reads the package the file holds, confirms with its
 * name and the container, then [Installer] installs it with a notification.
 */
class InstallActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val uri = intent.data ?: return finish()
        if (!OpenWithActivity.isAllowed(this, uri)) return finishWith(R.string.open_with_denied)
        val name = displayNameOf(uri) ?: uri.lastPathSegment.orEmpty()
        val type = intent.type ?: runCatching { contentResolver.getType(uri) }.getOrNull()
        val kind = LinuxInstall.kindOf(type, name) ?: return finishWith(R.string.install_unsupported)
        Thread {
            val containers = (DaemonConnection.withClient { it.containers() } as? DaemonResult.Ok)?.value.orEmpty()
            runOnUiThread { if (!isDestroyed) choose(containers, uri, name, kind) }
        }.start()
    }

    private fun choose(containers: List<LinuxContainer>, uri: Uri, name: String, kind: PackageKind) {
        if (containers.isEmpty()) return finishWith(R.string.install_no_container)
        if (containers.size == 1) return inspect(containers.single(), uri, name, kind)
        AlertDialog.Builder(this)
            .setTitle(R.string.install_choose)
            .setItems(containers.map { it.name }.toTypedArray()) { _, which -> inspect(containers[which], uri, name, kind) }
            .setOnCancelListener { finish() }
            .show()
    }

    // The file goes into the shared storage, where the container reads it; then the container says what it holds.
    private fun inspect(container: LinuxContainer, uri: Uri, name: String, kind: PackageKind) {
        val context = applicationContext
        Thread {
            val home = OpenWith.storageOf(container.user.ifEmpty { DEFAULT_USER }, container.isOwnHome)
            val path = FileBridge(context).containerPathOf(uri, home)
            val target = path?.let { Installer.inspect(container.name, kind, name, it) }
            runOnUiThread {
                if (isDestroyed) return@runOnUiThread
                when {
                    path == null -> finishWith(R.string.open_with_unreadable)
                    target == null -> finishWith(R.string.install_container_unsupported)
                    else -> confirm(container, target, path, name)
                }
            }
        }.start()
    }

    private fun confirm(container: LinuxContainer, target: InstallTarget, path: String, fileName: String) {
        val label = listOf(target.name, target.version).filter { it.isNotEmpty() }.joinToString(" ")
        val message = if (target.manager == LinuxInstall.APPIMAGE_MANAGER) R.string.install_appimage_message else R.string.install_message
        AlertDialog.Builder(this)
            .setTitle(getString(R.string.install_title, target.name))
            .setMessage(getString(message, label, container.name))
            .setPositiveButton(R.string.install_confirm) { _, _ ->
                Installer.start(applicationContext, container.name, target, path, fileName)
                finish()
            }
            .setNegativeButton(R.string.install_cancel) { _, _ -> finish() }
            .setOnCancelListener { finish() }
            .show()
    }

    private fun displayNameOf(uri: Uri): String? = runCatching {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
            cursor.takeIf { it.moveToFirst() }?.getString(0)
        }
    }.getOrNull()

    private fun finishWith(message: Int) {
        Toast.makeText(applicationContext, message, Toast.LENGTH_LONG).show()
        finish()
    }

    private companion object {
        /** The container's account when `list` did not name it (pc-containerd's default). */
        const val DEFAULT_USER = "user"
    }
}
