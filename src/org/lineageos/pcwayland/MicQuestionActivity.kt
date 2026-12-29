package org.lineageos.pcwayland

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.view.WindowManager

/**
 * Asks whether a container may use the microphone, once ([MicAccess]): its choice is ask and a Linux app of it began
 * to capture. The answer is kept for the container. No window of its own; it ends once answered or closed.
 */
class MicQuestionActivity : Activity() {
    private val container get() = intent.getStringExtra(EXTRA_CONTAINER).orEmpty()
    private var question: AlertDialog? = null // an overlay: it goes with this activity by hand

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState != null || container.isEmpty()) return finish()
        // An overlay, as PortalActivity's questions: it stays over the desk and the Linux window that is recording.
        question = AlertDialog.Builder(this)
            .setTitle(getString(R.string.mic_question_title, container))
            .setPositiveButton(R.string.portal_access_grant) { _, _ -> answer(true) }
            .setNegativeButton(R.string.portal_access_deny) { _, _ -> answer(false) }
            .setOnDismissListener { finish() }
            .create()
            .apply {
                window?.setType(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY)
                show()
            }
    }

    override fun onDestroy() {
        question?.dismiss()
        super.onDestroy()
    }

    private fun answer(isAllowed: Boolean) = (application as WaylandApp).micAccess.onAnswer(container, isAllowed)

    companion object {
        private const val EXTRA_CONTAINER = "org.lineageos.pcwayland.extra.MIC_CONTAINER"

        fun intentOf(context: Context, container: String): Intent =
            Intent(context, MicQuestionActivity::class.java).putExtra(EXTRA_CONTAINER, container)
    }
}
