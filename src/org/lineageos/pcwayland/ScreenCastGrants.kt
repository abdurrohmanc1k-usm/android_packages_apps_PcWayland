package org.lineageos.pcwayland

import android.content.Context
import org.lineageos.pcwayland.core.CastGrant
import org.lineageos.pcwayland.core.CastGrants
import org.lineageos.pcwayland.core.Portal
import java.security.SecureRandom

/**
 * The screen shares the person let apps repeat without a question (the portal's persist_mode), per app: the token the
 * app brings back, and the display it was. Those that last live in the preferences; the others go with their
 * container's session. [ScreenCastGrantsActivity] is where the person revokes them.
 */
class ScreenCastGrants(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
    private val random = SecureRandom()
    private val lock = Any()
    private var grants = CastGrants.parse(prefs.getString(KEY_GRANTS, null))

    /** The app's grant when [token] is the one it was given. */
    fun find(container: String, appId: String, token: String): CastGrant? = synchronized(lock) { grants.find(container, appId, token) }

    /** The grants of [container] (all when null). */
    fun of(container: String?): List<CastGrant> = synchronized(lock) { grants.of(container) }

    /** A new grant for the app, in place of its earlier one; null for an app without an id, which is not remembered. */
    fun remember(container: String, appId: String, displayKey: String, persistMode: Int): CastGrant? = synchronized(lock) {
        val grant = CastGrant(container, appId, newToken(), displayKey, persistMode >= Portal.PERSIST_UNTIL_REVOKED)
        grants = grants.with(grant)
        save()
        grant.takeIf { it in grants.all }
    }

    fun revoke(removed: Collection<CastGrant>) = synchronized(lock) {
        grants = grants.without(removed)
        save()
    }

    /** The container's session ended: what was kept only for it goes. */
    fun onSessionEnded(container: String) = synchronized(lock) { grants = grants.withoutTransient(container) }

    private fun newToken(): String = ByteArray(TOKEN_BYTES).also(random::nextBytes).joinToString("") { "%02x".format(it) }

    private fun save() = prefs.edit().putString(KEY_GRANTS, grants.write()).apply()

    private companion object {
        const val PREFS = "screencast_grants"
        const val KEY_GRANTS = "grants"
        const val TOKEN_BYTES = 16
    }
}
