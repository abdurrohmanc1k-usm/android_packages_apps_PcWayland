package org.lineageos.pcwayland

import android.app.Activity
import android.app.AlertDialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Typeface
import android.os.Bundle
import android.widget.TextView

/**
 * The Details of "<app> closed while opening" ([LaunchNotice.onClosed]): the last lines the app wrote to stderr,
 * selectable, with Copy for a bug report.
 */
class LaunchErrorActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val title = intent.getStringExtra(EXTRA_TITLE) ?: return finish()
        val details = intent.getStringExtra(EXTRA_DETAILS).orEmpty()
        val dialog = AlertDialog.Builder(this)
            .setTitle(title)
            .setMessage(details)
            .setPositiveButton(R.string.launch_copy) { _, _ ->
                getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText(title, details))
                finish()
            }
            .setNegativeButton(R.string.launch_close) { _, _ -> finish() }
            .setOnCancelListener { finish() }
            .show()
        dialog.findViewById<TextView>(android.R.id.message)?.apply {
            setTextIsSelectable(true)
            typeface = Typeface.MONOSPACE
        }
    }

    companion object {
        private const val EXTRA_TITLE = "org.lineageos.pcwayland.extra.ERROR_TITLE"
        private const val EXTRA_DETAILS = "org.lineageos.pcwayland.extra.ERROR_DETAILS"

        fun intentFor(context: Context, title: String, details: String): Intent =
            Intent(context, LaunchErrorActivity::class.java)
                .putExtra(EXTRA_TITLE, title)
                .putExtra(EXTRA_DETAILS, details)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    }
}
