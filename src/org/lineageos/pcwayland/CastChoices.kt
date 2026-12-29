package org.lineageos.pcwayland

import android.content.Context
import android.view.View
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import org.lineageos.pcwayland.core.Portal

/**
 * What the sharing question asks besides "share": which display (when there are several to pick from) and whether to
 * remember the choice for the app (when the app asked to). [view] is null when there is nothing to choose.
 */
class CastChoices(context: Context, private val displays: List<CastDisplays.Choice>, isRememberable: Boolean) {
    private val group = RadioGroup(context)
    private val ids = displays.map { View.generateViewId() }
    private val remember = CheckBox(context).apply { setText(R.string.screencast_remember) }

    val view: View? = when {
        displays.size < 2 && !isRememberable -> null
        else -> LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            val side = (PADDING_DP * context.resources.displayMetrics.density).toInt()
            setPadding(side, 0, side, 0)
            if (displays.size > 1) addView(group)
            if (isRememberable) addView(remember)
        }
    }

    init {
        displays.forEachIndexed { index, choice ->
            group.addView(RadioButton(context).apply { id = ids[index]; text = choice.label })
        }
        ids.firstOrNull()?.let(group::check)
    }

    /** The display picked, the default one when there was nothing to pick from. */
    val displayId: Int get() = displays.getOrNull(ids.indexOf(group.checkedRadioButtonId))?.id ?: Portal.CAST_DISPLAY

    val isRemembered: Boolean get() = remember.parent != null && remember.isChecked

    private companion object {
        const val PADDING_DP = 24
    }
}
