package org.lineageos.pcwayland

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.view.WindowManager
import android.widget.Toast
import org.lineageos.pcwayland.core.CastGrant

/**
 * The screen shares Linux apps may repeat without asking (ScreenCastGrants), where the person revokes them: from a Linux
 * app's "App info" (those of its container). An app asks again the next time it shares. No window of its own: an
 * application overlay over the desktop, as PortalActivity's questions.
 */
class ScreenCastGrantsActivity : Activity() {
    private val grants get() = (application as WaylandApp).portal.castGrants
    private var list: AlertDialog? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState != null) return finish()
        val remembered = grants.of(intent.getStringExtra(EXTRA_CONTAINER))
        if (remembered.isEmpty()) {
            Toast.makeText(this, R.string.screencast_grants_none, Toast.LENGTH_SHORT).show()
            return finish()
        }
        val checked = BooleanArray(remembered.size)
        list = AlertDialog.Builder(this)
            .setTitle(R.string.screencast_grants_title)
            .setMultiChoiceItems(Array<CharSequence>(remembered.size) { labelOf(remembered[it]) }, checked) { _, which, isChecked -> checked[which] = isChecked }
            .setPositiveButton(R.string.screencast_grants_revoke) { _, _ -> grants.revoke(remembered.filterIndexed { i, _ -> checked[i] }) }
            .setNegativeButton(R.string.shortcuts_close, null)
            .setOnDismissListener { finish() }
            .create()
            .apply {
                window?.setType(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY)
                show()
            }
    }

    override fun onDestroy() {
        list?.dismiss()
        super.onDestroy()
    }

    private fun labelOf(grant: CastGrant) = grant.appId.ifEmpty { grant.container }

    companion object {
        private const val EXTRA_CONTAINER = "org.lineageos.pcwayland.extra.CAST_GRANTS_CONTAINER"

        /** The remembered shares of [container] (all when null). */
        fun intentOf(context: Context, container: String?): Intent =
            Intent(context, ScreenCastGrantsActivity::class.java).putExtra(EXTRA_CONTAINER, container)
    }
}
