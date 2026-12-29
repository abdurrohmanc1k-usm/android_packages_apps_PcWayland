package org.lineageos.pcwayland

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.net.Uri
import android.os.Bundle
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.print.PageRange
import android.print.PrintAttributes
import android.print.PrintDocumentAdapter
import android.print.PrintDocumentInfo
import android.print.PrintManager
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.webkit.MimeTypeMap
import android.widget.ImageView
import android.widget.Toast
import org.lineageos.pcwayland.core.PortalColors
import org.lineageos.pcwayland.core.PortalRequest
import java.io.File
import java.io.FileOutputStream
import kotlin.reflect.KClass

/**
 * What a Linux app asked through the portal and the person answers in Android ([LinuxPortal]): the document
 * picker (open files or a folder, save a file), a permission question, the camera, sharing the screen, global shortcuts, typing
 * into Linux windows, a wallpaper, who the person is, the location permission, an app to open a file or link with, a pixel of the screen's picture (the eyedropper), or Android's print dialog for a PDF. No window of its own; it ends once answered.
 */
class PortalActivity : Activity() {
    private val portal get() = (application as WaylandApp).portal
    private val token get() = intent.getStringExtra(EXTRA_TOKEN).orEmpty()
    private var isAnswered = false
    private var question: Dialog? = null // an overlay: it goes with this activity by hand

    private val starters: Map<KClass<out PortalRequest>, (LinuxPortal.Waiting) -> Unit> = mapOf(
        PortalRequest.OpenFiles::class to { pick(openIntentOf(it.request as PortalRequest.OpenFiles)) },
        PortalRequest.SaveFile::class to { pick(saveIntentOf(it.request as PortalRequest.SaveFile)) },
        PortalRequest.SaveFiles::class to { pick(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)) },
        PortalRequest.Access::class to { ask(it.request as PortalRequest.Access) },
        PortalRequest.ScreenCastStart::class to ::askToShare,
        PortalRequest.ShortcutsBind::class to ::askForShortcuts,
        PortalRequest.RemoteStart::class to ::askToType,
        PortalRequest.CameraAccess::class to ::askForCamera,
        PortalRequest.LocationStart::class to { requestPermissions(LinuxLocation.PERMISSIONS, REQUEST_LOCATION) },
        PortalRequest.Wallpaper::class to ::askToSetWallpaper,
        PortalRequest.Account::class to ::askForAccount,
        PortalRequest.ChooseApp::class to { chooseApp(it.request as PortalRequest.ChooseApp) },
        PortalRequest.PickColor::class to ::pickColor,
        PortalRequest.Print::class to { print(it.request as PortalRequest.Print, it.printFile) },
    )

    // By isDirectory.
    private val openIntents: Map<Boolean, (PortalRequest.OpenFiles) -> Intent> = mapOf(
        true to { _ -> Intent(Intent.ACTION_OPEN_DOCUMENT_TREE) },
        false to { request ->
            Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType(request.mimeTypes.singleOrNull() ?: ANY_TYPE)
                .putExtra(Intent.EXTRA_MIME_TYPES, request.mimeTypes.toTypedArray())
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, request.isMultiple)
        },
    )

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState != null) return
        val waiting = portal.waitingOf(token)
        val starter = waiting?.let { starters[it.request::class] }
        if (waiting == null || starter == null) return finish()
        starter(waiting)
    }

    override fun onDestroy() {
        question?.dismiss()
        answer(false)
        super.onDestroy()
    }

    @Deprecated("Activity results")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        isAnswered = true
        portal.onDocuments(token, urisOf(data).takeIf { resultCode == RESULT_OK }.orEmpty())
        finish()
    }

    // Android's own question for the location permission; the answer starts the client or tells it no.
    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        answer(grantResults.any { it == PackageManager.PERMISSION_GRANTED })
        finish()
    }

    private fun answer(isDone: Boolean) {
        if (isAnswered) return
        isAnswered = true
        portal.onAnswered(token, isDone)
    }

    private fun pick(intent: Intent) {
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(intent, REQUEST_DOCUMENTS)
        } catch (e: ActivityNotFoundException) {
            finish()
        }
    }

    private fun openIntentOf(request: PortalRequest.OpenFiles) = openIntents.getValue(request.isDirectory)(request)

    private fun saveIntentOf(request: PortalRequest.SaveFile): Intent {
        val extension = request.name.substringAfterLast('.', "").lowercase()
        val type = request.mimeType.ifEmpty { MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension) ?: BINARY_TYPE }
        return Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType(type)
            .putExtra(Intent.EXTRA_TITLE, request.name)
    }

    private fun urisOf(data: Intent?): List<Uri> {
        val clip = data?.clipData ?: return listOfNotNull(data?.data)
        return (0 until clip.itemCount).mapNotNull { clip.getItemAt(it).uri }
    }

    private fun ask(request: PortalRequest.Access) {
        AlertDialog.Builder(this)
            .setTitle(request.title)
            .setMessage(listOf(request.subtitle, request.body).filter { it.isNotBlank() }.joinToString("\n\n"))
            .setPositiveButton(request.grantLabel.ifEmpty { getString(R.string.portal_access_grant) }) { _, _ -> answer(true) }
            .setNegativeButton(request.denyLabel.ifEmpty { getString(R.string.portal_access_deny) }) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    // The apps AppChooser offers, by name: one tap picks it; dismissing cancels.
    private fun chooseApp(request: PortalRequest.ChooseApp) {
        AlertDialog.Builder(this)
            .setTitle(R.string.portal_choose_app)
            .setItems(request.choices.map { it.name }.toTypedArray()) { _, which ->
                isAnswered = true
                portal.onPicked(token, request.choices[which].id)
            }
            .setNegativeButton(R.string.portal_access_cancel) { _, _ -> }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    // The picture itself, small, and a question: nothing changes before the person agrees.
    private fun askToSetWallpaper(waiting: LinuxPortal.Waiting) {
        val file = waiting.picture ?: return finish()
        val request = waiting.request as PortalRequest.Wallpaper
        val preview = ImageView(this).apply {
            setImageBitmap(WallpaperPictures.decode(file, resources.displayMetrics, PREVIEW_PIXELS))
            adjustViewBounds = true
        }
        val message = WALLPAPER_MESSAGES[request.setOn] ?: R.string.wallpaper_message
        AlertDialog.Builder(this)
            .setTitle(R.string.wallpaper_title)
            .setMessage(message)
            .setView(preview)
            .setPositiveButton(R.string.wallpaper_set) { _, _ -> answer(true) }
            .setNegativeButton(R.string.portal_access_cancel) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    private fun askForAccount(waiting: LinuxPortal.Waiting) {
        val request = waiting.request as PortalRequest.Account
        AlertDialog.Builder(this)
            .setTitle(titleOf(request.appId, waiting.peer.container, R.string.account_title, R.string.account_title_unknown))
            .setMessage(request.reason.ifEmpty { getString(R.string.account_message) })
            .setPositiveButton(R.string.account_share) { _, _ -> answer(true) }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    // Which display, when the app did not name one and there is a choice, and whether to remember the answer, when
    // the app asked to be able to.
    private fun askToShare(waiting: LinuxPortal.Waiting) {
        val request = waiting.request as PortalRequest.ScreenCastStart
        val displays = CastDisplays.list(this).takeIf { request.display == null }.orEmpty()
        val choices = CastChoices(this, displays, request.persistMode > 0 && request.appId.isNotEmpty())
        AlertDialog.Builder(this)
            .setTitle(getString(R.string.screencast_title, request.appId.ifEmpty { waiting.peer.container }))
            .setMessage(R.string.screencast_message)
            .apply { choices.view?.let { setView(it) } }
            .setPositiveButton(R.string.screencast_share) { _, _ ->
                portal.onCastChosen(token, request.display ?: choices.displayId, choices.isRemembered)
                answer(true)
            }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    // The keys and what each does; then the ones the app cannot have (their keys are in use or unknown here).
    private fun askForShortcuts(waiting: LinuxPortal.Waiting) {
        val request = waiting.request as PortalRequest.ShortcutsBind
        val plan = waiting.shortcutPlan ?: return finish()
        val lines = plan.asked.map { "${it.keys?.label.orEmpty()}: ${it.description.ifEmpty { it.shortcutId }}" }
        val refused = plan.refused.map { it.description.ifEmpty { it.id } }
        val message = listOfNotNull(
            lines.joinToString("\n"),
            refused.takeIf { it.isNotEmpty() }?.let { getString(R.string.shortcuts_refused, it.joinToString(", ")) },
        ).joinToString("\n\n")
        AlertDialog.Builder(this)
            .setTitle(titleOf(request.appId, waiting.peer.container, R.string.shortcuts_title, R.string.shortcuts_title_unknown))
            .setMessage(message)
            .setPositiveButton(R.string.portal_access_grant) { _, _ -> answer(true) }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    private fun askToType(waiting: LinuxPortal.Waiting) {
        val request = waiting.request as PortalRequest.RemoteStart
        AlertDialog.Builder(this)
            .setTitle(titleOf(request.appId, waiting.peer.container, R.string.remote_title, R.string.remote_title_unknown))
            .setMessage(R.string.remote_message)
            .setPositiveButton(R.string.portal_access_grant) { _, _ -> answer(true) }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    // Kept for the container (LinuxCameraAccess): only a button answers; a dismissal asks again next time.
    private fun askForCamera(waiting: LinuxPortal.Waiting) {
        AlertDialog.Builder(this)
            .setTitle(getString(R.string.camera_access_title, waiting.peer.container))
            .setMessage(R.string.camera_access_message)
            .setPositiveButton(R.string.portal_access_grant) { _, _ -> choose(true) }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> choose(false) }
            .setOnDismissListener { finish() }
            .showOnTop()
    }

    private fun choose(isAllowed: Boolean) {
        if (isAnswered) return
        isAnswered = true
        portal.onChosen(token, isAllowed)
    }

    // The display as it was when the app asked, over everything: a tap on it picks that pixel. Back cancels.
    private fun pickColor(waiting: LinuxPortal.Waiting) {
        val screen = waiting.screen ?: return finish()
        val picture = ImageView(this).apply {
            setImageBitmap(screen)
            scaleType = ImageView.ScaleType.FIT_XY
            setOnTouchListener { view, event -> onPictureTouched(view, event, screen) }
        }
        question = Dialog(this, android.R.style.Theme_Black_NoTitleBar_Fullscreen).apply {
            setContentView(picture)
            window?.setType(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY)
            window?.addFlags(WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS)
            setOnDismissListener { finish() }
            show()
        }
        Toast.makeText(this, R.string.portal_pick_color_hint, Toast.LENGTH_SHORT).show()
    }

    // The tap's place on the view, scaled to the picture's pixels; lifting the finger (or the button) picks.
    private fun onPictureTouched(view: View, event: MotionEvent, screen: Bitmap): Boolean {
        if (event.actionMasked != MotionEvent.ACTION_UP) return true
        val x = (event.x * screen.width / view.width).toInt().coerceIn(0, screen.width - 1)
        val y = (event.y * screen.height / view.height).toInt().coerceIn(0, screen.height - 1)
        val color = PortalColors.hexOf(screen.getPixel(x, y))
        question?.dismiss()
        isAnswered = true
        portal.onPicked(token, color)
        return true
    }

    // Outside Flatpak the app id is usually empty: the container names where the app runs.
    private fun titleOf(appId: String, container: String, withApp: Int, withContainer: Int): String =
        appId.takeIf { it.isNotEmpty() }?.let { getString(withApp, it) } ?: getString(withContainer, container)

    // The question is an application overlay, over every window of the desktop. This activity is a transparent
    // task that the shell keeps fullscreen, out of the desk, and the desk comes back over it as soon as a Linux
    // window opens or is raised there: OBS opens its source's properties while it asks to share the screen, and the
    // question was hidden under them. An overlay stays over the desk and its new windows and takes the focus (a
    // window without an activity is not held back by the focused app).
    private fun AlertDialog.Builder.showOnTop() {
        question = create().apply {
            window?.setType(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY)
            show()
        }
    }

    // The print dialog belongs to this activity: it ends when the print framework is done with the PDF.
    private fun print(request: PortalRequest.Print, file: File?) {
        file ?: return finish()
        val name = request.title.ifEmpty { getString(R.string.portal_print_job) }
        getSystemService(PrintManager::class.java).print(name, PdfAdapter(name, file), PrintAttributes.Builder().build())
    }

    private inner class PdfAdapter(private val name: String, private val file: File) : PrintDocumentAdapter() {
        @Volatile
        private var isWritten = false

        override fun onLayout(
            oldAttributes: PrintAttributes?,
            newAttributes: PrintAttributes,
            cancellationSignal: CancellationSignal,
            callback: LayoutResultCallback,
            extras: Bundle?,
        ) {
            if (cancellationSignal.isCanceled) return callback.onLayoutCancelled()
            val info = PrintDocumentInfo.Builder(name).setContentType(PrintDocumentInfo.CONTENT_TYPE_DOCUMENT).build()
            callback.onLayoutFinished(info, oldAttributes != newAttributes)
        }

        // Off the main thread: a PDF can be large.
        override fun onWrite(
            pages: Array<out PageRange>,
            destination: ParcelFileDescriptor,
            cancellationSignal: CancellationSignal,
            callback: WriteResultCallback,
        ) {
            Thread {
                runCatching { file.inputStream().use { input -> FileOutputStream(destination.fileDescriptor).use { input.copyTo(it) } } }
                    .onSuccess {
                        isWritten = true
                        callback.onWriteFinished(arrayOf(PageRange.ALL_PAGES))
                    }
                    .onFailure { callback.onWriteFailed(it.message) }
            }.start()
        }

        override fun onFinish() {
            answer(isWritten)
            finish()
        }
    }

    companion object {
        private const val EXTRA_TOKEN = "org.lineageos.pcwayland.extra.PORTAL_TOKEN"
        private const val REQUEST_DOCUMENTS = 1
        private const val REQUEST_LOCATION = 2
        private const val PREVIEW_PIXELS = 720
        private val WALLPAPER_MESSAGES = mapOf(
            "background" to R.string.wallpaper_message_home,
            "lockscreen" to R.string.wallpaper_message_lock,
        )
        private const val ANY_TYPE = "*/*"
        private const val BINARY_TYPE = "application/octet-stream"

        fun intentOf(context: Context, token: String): Intent =
            Intent(context, PortalActivity::class.java).putExtra(EXTRA_TOKEN, token)
    }
}
